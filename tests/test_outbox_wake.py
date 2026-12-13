"""SQL-level policy/expiry regression, not a C++ or hardware test."""
import re,sqlite3,unittest
from pathlib import Path
s=(Path(__file__).resolve().parents[1]/'src/storage/Database.cpp').read_text()
schema=re.search(r'execOrThrow\(q, "(CREATE TABLE IF NOT EXISTS outbox .*?)"\);',s)[1]
query=re.search(r'q.prepare\("(UPDATE outbox SET next_attempt_ms=\? WHERE target_id=.*?policy IN .*?)"\);',s)[1]
class Wake(unittest.TestCase):
 def test_policy_expiry_backoff(self):
  db=sqlite3.connect(':memory:'); self.addCleanup(db.close); db.execute(schema)
  for i in range(7): db.execute('INSERT INTO outbox VALUES(?,?,?,?,?,?,?,?,?,?)',(str(i),'peer',b'x',i,'message',str(i),0,10000,50000,5))
  db.execute('INSERT INTO outbox VALUES(?,?,?,?,?,?,?,?,?,?)',('other','other',b'x',0,'message','other',0,10000,50000,5))
  db.execute('INSERT INTO outbox VALUES(?,?,?,?,?,?,?,?,?,?)',('expired','peer',b'x',0,'message','expired',0,10000,500,5))
  db.execute('INSERT INTO outbox VALUES(?,?,?,?,?,?,?,?,?,?)',('due','peer',b'x',0,'message','due',0,100,50000,5))
  db.execute(query,(1000,'peer',1000,1000,2,0,4,5,6))
  rows=dict(db.execute('SELECT id,next_attempt_ms FROM outbox'))
  self.assertEqual({k for k,v in rows.items() if v==1000},{'0','2','4','5','6'})
  self.assertEqual(rows['due'],100); self.assertEqual(rows['expired'],10000); self.assertEqual(rows['other'],10000)
  self.assertEqual(list(db.execute('SELECT DISTINCT attempts FROM outbox')),[(5,)])
if __name__=='__main__': unittest.main(verbosity=2)
