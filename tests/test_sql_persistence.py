"""SQL-level reproduction; does not execute Qt or C++ bindings."""
import re, sqlite3, unittest
from pathlib import Path

SOURCE = (Path(__file__).resolve().parents[1] / 'src/storage/Database.cpp').read_text()
SCHEMA = re.search(r'execOrThrow\(q, "(CREATE TABLE IF NOT EXISTS messages .*?)"\);', SOURCE)[1]
INSERT = re.search(r'q.prepare\("(INSERT INTO messages\(.*?ON CONFLICT\(id\) DO NOTHING)"\);', SOURCE)[1]
OLD = INSERT.replace('INSERT INTO', 'INSERT OR IGNORE INTO', 1).replace(' ON CONFLICT(id) DO NOTHING', '')

class Persistence(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(':memory:')
        self.addCleanup(self.db.close)
        self.db.execute(SCHEMA)
        self.values = ['m1','c1','alice','body',1500,'local','quoted-1',0,'text','','','',0,None]
    def test_old_silently_drops_reply(self):
        values = self.values.copy(); values[9:12] = [None]*3
        self.db.execute(OLD, values)
        self.assertEqual(self.db.execute('SELECT COUNT(*) FROM messages').fetchone()[0],0)
    def test_new_persists_reply(self):
        self.db.execute(INSERT,self.values)
        self.assertEqual(self.db.execute('SELECT text,reply_to_message_id,edited_at_ms FROM messages').fetchone(),('body','quoted-1',0))
    def test_new_duplicate_preserves_original(self):
        self.db.execute(INSERT,self.values)
        values=self.values.copy(); values[3]='replacement'
        self.db.execute(INSERT,values)
        self.assertEqual(self.db.execute('SELECT text FROM messages').fetchall(),[('body',)])
    def test_new_required_null_not_ignored(self):
        values=self.values.copy(); values[2]=None
        with self.assertRaises(sqlite3.IntegrityError): self.db.execute(INSERT,values)
    def test_file_offer_without_text(self):
        values=self.values.copy(); values[3]=''; values[6]=''; values[8:14]=['file','t1','demo.bin','application/octet-stream',512,b'\x11'*32]
        self.db.execute(INSERT,values)
        self.assertEqual(self.db.execute('SELECT text,kind,file_transfer_id,file_size,length(file_sha256) FROM messages').fetchone(),('','file','t1',512,32))
if __name__=='__main__': unittest.main(verbosity=2)
