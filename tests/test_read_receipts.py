import re, sqlite3, unittest
from pathlib import Path
s=(Path(__file__).resolve().parents[1]/'src/storage/Database.cpp').read_text()
def schema(name): return re.search(r'execOrThrow\(q, "(CREATE TABLE IF NOT EXISTS '+name+r' .*?)"\);',s)[1]
def stmt(prefix): return re.search(r'q.prepare\("('+re.escape(prefix)+r'.*?)"\);',s)[1]
class Receipts(unittest.TestCase):
 def test_no_downgrade_and_recipient_binding(self):
  db=sqlite3.connect(':memory:');self.addCleanup(db.close);db.execute(schema('deliveries'))
  save=stmt('INSERT INTO deliveries(message_id,recipient_id,state,transport)')
  read=stmt("UPDATE deliveries SET state='read'")
  update=stmt('UPDATE deliveries SET state=CASE WHEN')
  db.execute(save,('m','bob','delivered','LAN'));db.execute(save,('m','eve','sent','LAN'))
  self.assertEqual(db.execute(read,('m','mallory')).rowcount,0)
  db.execute(read,('m','bob'));db.execute(update,('delivered','m','bob'));db.execute(save,('m','bob','sent','BT'))
  self.assertEqual(dict(db.execute('SELECT recipient_id,state FROM deliveries')),{'bob':'read','eve':'sent'})
 def test_exact_unviewed_ids_not_timestamp_or_counter(self):
  db=sqlite3.connect(':memory:');self.addCleanup(db.close);db.execute(schema('messages'))
  for id,conv,ts,state,kind in [('new','a',2,'received-unviewed','text'),('late','a',1,'received-unviewed','text'),('old','a',3,'received','text'),('other','b',0,'received-unviewed','text'),('file','a',4,'received-unviewed','file')]:
   db.execute('INSERT INTO messages(id,conversation_id,sender_id,text,timestamp_ms,state,kind) VALUES(?,?,?,?,?,?,?)',(id,conv,'bob','',ts,state,kind))
  query=stmt('SELECT id FROM messages WHERE conversation_id=? AND state=')
  mark=stmt("UPDATE messages SET state='received'")
  self.assertEqual(db.execute(query,('a',)).fetchall(),[('late',),('new',)])
  db.execute(mark,('late',));self.assertEqual(db.execute(query,('a',)).fetchall(),[('new',)])
 def test_cancel_only_receipt_outbox(self):
  db=sqlite3.connect(':memory:');self.addCleanup(db.close);db.execute(schema('outbox'))
  for id,kind in [('a','message'),('b','read-receipt'),('c','ack')]:
   db.execute('INSERT INTO outbox VALUES(?,?,?,?,?,?,?,?,?,?)',(id,'peer',b'x',0,kind,id,0,100,1000,0))
  db.execute(stmt("DELETE FROM outbox WHERE kind='read-receipt'"))
  self.assertEqual(db.execute('SELECT id FROM outbox ORDER BY id').fetchall(),[('a',),('c',)])
if __name__=='__main__': unittest.main(verbosity=2)
