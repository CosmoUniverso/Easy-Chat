import os
import unittest

from relay.protocol import OP_ACK, OP_DELIVER, OP_SEND, ProtocolError, RelayFrame, decode_frame, encode_frame


class ProtocolTests(unittest.TestCase):
    def test_roundtrip_send(self):
        packet = os.urandom(16)
        frame = RelayFrame(OP_SEND, "peer-B", packet, b"opaque-e2ee")
        self.assertEqual(decode_frame(encode_frame(frame)), frame)

    def test_roundtrip_deliver(self):
        packet = os.urandom(16)
        frame = RelayFrame(OP_DELIVER, "peer-A", packet, b"ciphertext")
        self.assertEqual(decode_frame(encode_frame(frame)), frame)

    def test_ack_has_no_body(self):
        packet = os.urandom(16)
        frame = RelayFrame(OP_ACK, "", packet)
        self.assertEqual(decode_frame(encode_frame(frame)), frame)
        with self.assertRaises(ProtocolError):
            RelayFrame(OP_ACK, "x", packet)

    def test_reject_trailing_bytes(self):
        frame = encode_frame(RelayFrame(OP_SEND, "peer-B", os.urandom(16), b"x")) + b"junk"
        with self.assertRaises(ProtocolError):
            decode_frame(frame)

    def test_payload_limit(self):
        raw = encode_frame(RelayFrame(OP_SEND, "peer-B", os.urandom(16), b"12345"))
        with self.assertRaises(ProtocolError):
            decode_frame(raw, max_payload=4)


if __name__ == "__main__":
    unittest.main()
