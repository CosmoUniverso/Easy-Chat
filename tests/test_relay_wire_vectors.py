"""Verify fixture bytes against the bundled Python relay implementation."""
import re,sys,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'server/relay'))
from relay.protocol import RelayFrame,encode_frame,OP_SEND,OP_DELIVER,OP_ACK
from relay.auth import AuthBackend
class RelayWireVectors(unittest.TestCase):
    def test_vectors(self):
        raw=(ROOT/'tests/RelayWireVectors.h').read_text()
        v={k:bytes(map(int,nums.split(','))) for k,nums in re.findall(r'Bytes (\w+)\{([0-9,]+)\}',raw)}
        peer='peer-测试'; packet=bytes(range(16)); payload=b'\x00\xffopaque'
        self.assertEqual(v,{'sendVector':encode_frame(RelayFrame(OP_SEND,peer,packet,payload)),
            'deliverVector':encode_frame(RelayFrame(OP_DELIVER,peer,packet,payload)),
            'ackVector':encode_frame(RelayFrame(OP_ACK,'',packet)),
            'authVector':AuthBackend._proof_message(peer,'2026-10-a',bytes(range(32)),bytes(range(32,64)))})
if __name__=='__main__':unittest.main()
