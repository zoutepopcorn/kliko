import base64
import datetime
import hashlib
import json
import struct
import sys
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

APPLE_EPOCH = 978307200

def load_private_key_b64(value):
    cleaned = value.strip()
    if cleaned.endswith(".json"):
        with open(cleaned, "r", encoding="utf-8") as f:
            content = json.load(f)
        item = content[0] if isinstance(content, list) else content
        return item.get("privateKey") or item.get("private_key")
    return cleaned

def decrypt_payload(priv_key_b64, payload_b64):
    raw = base64.b64decode(payload_b64)
    timestamp = struct.unpack(">I", raw[0:4])[0] + APPLE_EPOCH
    data = raw[:4] + raw[5:] if len(raw) > 88 else raw
    confidence = data[4]
    eph_key_bytes = data[5:62]
    enc_data = data[62:72]
    tag = data[72:88]

    priv_int = int.from_bytes(base64.b64decode(priv_key_b64), "big")
    priv_key = ec.derive_private_key(priv_int, ec.SECP224R1())
    eph_pub_key = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP224R1(), eph_key_bytes)

    shared_secret = priv_key.exchange(ec.ECDH(), eph_pub_key)
    derived = hashlib.sha256(shared_secret + b"\x00\x00\x00\x01" + eph_key_bytes).digest()
    decryption_key = derived[:16]
    iv = derived[16:]

    decryptor = Cipher(algorithms.AES(decryption_key), modes.GCM(iv, tag)).decryptor()
    plaintext = decryptor.update(enc_data) + decryptor.finalize()

    lat = struct.unpack(">i", plaintext[0:4])[0] / 10000000.0
    lon = struct.unpack(">i", plaintext[4:8])[0] / 10000000.0
    accuracy = plaintext[8]
    status = plaintext[9]

    dt_utc = datetime.datetime.fromtimestamp(timestamp, tz=datetime.timezone.utc)
    dt_local = dt_utc.astimezone()
    return {
        "timestamp_utc": dt_utc.isoformat(),
        "timestamp_local": dt_local.strftime("%Y-%m-%d %H:%M:%S %Z"),
        "latitude": lat,
        "longitude": lon,
        "accuracy_m": accuracy,
        "confidence": confidence,
        "status": status,
        "maps_url": f"https://maps.google.com/?q={lat},{lon}",
    }

def main():
    if len(sys.argv) != 3:
        print("Gebruik: python3 decrypt_report.py <kliko_devices.json_of_private_key> <payload_b64>")
        sys.exit(1)

    priv_key_b64 = load_private_key_b64(sys.argv[1])
    if not priv_key_b64:
        print("Geen privateKey gevonden in het opgegeven JSON-bestand.")
        sys.exit(1)

    result = decrypt_payload(priv_key_b64, sys.argv[2])
    print(json.dumps(result, indent=2))

if __name__ == "__main__":
    main()