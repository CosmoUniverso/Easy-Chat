"""Static source validation; not a runtime or C++ test."""
import hashlib,json,re,unittest,xml.etree.ElementTree as ET
from collections import Counter
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def catalog(lang):
    tree=ET.parse(ROOT/f'translations/echat_{lang}.ts')
    result={}
    for ctx in tree.findall('context'):
        for m in ctx.findall('message'):
            key=(ctx.findtext('name'),m.findtext('source')); assert key not in result
            result[key]=m.findtext('translation')
    return result
def tokens(s): return Counter(re.findall(r'%[1-9]\d*',s))
class TestModular(unittest.TestCase):
    def test_activation_definitions(self):
        for name in ('MainWindow', 'FullMainWindow'):
            source=(ROOT/f'src/ui/{name}.cpp').read_text()
            self.assertEqual(len(re.findall(r'void\s+'+name+r'::activateConversation\s*\(const QString &id\)\s*\{',source)),1,name)
    def test_baseline(self):
        for f,d in json.loads((ROOT/'tests/baseline_sha256.json').read_text()).items():
            self.assertEqual(hashlib.sha256((ROOT/f).read_bytes()).hexdigest(),d,f)
    def test_catalogs(self):
        cats=[catalog(l) for l in ('en','es','zh_Hans')]
        for c in cats:
            self.assertEqual(len(c),227)
            self.assertEqual(c.keys(),cats[0].keys())
            for k,v in c.items():
                self.assertTrue(v); self.assertEqual(tokens(k[1]),tokens(v),k)
        self.assertEqual(len(catalog('it')),16)
    def test_source_translation_calls(self):
        c=catalog('en')
        for p in (ROOT/'src').rglob('*.cpp'):
            for context,literal in re.findall(r'QCoreApplication::translate\("(EChat|Extensions)", ("(?:\\.|[^"\\])*")\)',p.read_text()):
                self.assertIn((context,json.loads(literal)),c,p)
    def test_relay_not_claimed_integrated(self):
        self.assertIn('0.1.0.dev9',(ROOT/'server/relay/pyproject.toml').read_text())
        self.assertIn('localAvailable() const override { return false; }',(ROOT/'src/transport/internet/RelayTransport.h').read_text())
    def test_release_disabled(self):
        workflow=(ROOT/'.github/workflows/release.yml').read_text()
        self.assertNotIn('action-gh-release',workflow);self.assertNotIn('contents: write',workflow)
        self.assertIn('ctest --test-dir build',workflow)
if __name__=='__main__': unittest.main(verbosity=2)
