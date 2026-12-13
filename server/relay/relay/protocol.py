from __future__ import annotations

from dataclasses import dataclass
import struct

MAGIC = b"ECR1"
HEADER = struct.Struct("!4sBBH16sI")
OP_SEND = 1
OP_DELIVER = 2
OP_ACK = 3
MAX_PEER_ID_BYTES = 128


class ProtocolError(ValueError):
    pass


@dataclass(frozen=True, slots=True)
class RelayFrame:
    op: int
    peer_id: str
    packet_id: bytes
    payload: bytes = b""

    def __post_init__(self) -> None:
        if self.op not in (OP_SEND, OP_DELIVER, OP_ACK):
            raise ProtocolError(f"unsupported op {self.op}")
        if len(self.packet_id) != 16:
            raise ProtocolError("packet_id must be exactly 16 bytes")
        peer_bytes = self.peer_id.encode("utf-8")
        if len(peer_bytes) > MAX_PEER_ID_BYTES:
            raise ProtocolError("peer id too long")
        if self.op == OP_ACK and (self.peer_id or self.payload):
            raise ProtocolError("ACK frames must not carry peer_id or payload")
        if self.op in (OP_SEND, OP_DELIVER) and not self.peer_id:
            raise ProtocolError("SEND/DELIVER requires peer_id")


def encode_frame(frame: RelayFrame) -> bytes:
    peer = frame.peer_id.encode("utf-8")
    payload = bytes(frame.payload)
    return HEADER.pack(MAGIC, frame.op, 0, len(peer), frame.packet_id, len(payload)) + peer + payload


def decode_frame(data: bytes, *, max_payload: int = 2 * 1024 * 1024) -> RelayFrame:
    if len(data) < HEADER.size:
        raise ProtocolError("truncated header")
    magic, op, reserved, peer_len, packet_id, payload_len = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise ProtocolError("bad magic")
    if reserved != 0:
        raise ProtocolError("reserved byte must be zero")
    if op not in (OP_SEND, OP_DELIVER, OP_ACK):
        raise ProtocolError("unsupported op")
    if peer_len > MAX_PEER_ID_BYTES:
        raise ProtocolError("peer id too long")
    if payload_len > max_payload:
        raise ProtocolError("payload too large")
    expected = HEADER.size + peer_len + payload_len
    if len(data) != expected:
        raise ProtocolError("frame length mismatch")
    peer_raw = data[HEADER.size : HEADER.size + peer_len]
    payload = data[HEADER.size + peer_len :]
    try:
        peer_id = peer_raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ProtocolError("peer id is not valid UTF-8") from exc
    frame = RelayFrame(op=op, peer_id=peer_id, packet_id=packet_id, payload=payload)
    return frame
