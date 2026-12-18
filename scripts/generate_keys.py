import base64
import hashlib
import json
import os
import sys
from cryptography.hazmat.primitives.asymmetric import ec

def generate_keypair(prefix, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    priv_key = ec.generate_private_key(ec.SECP224R1())
    priv_bytes = priv_key.private_numbers().private_value.to_bytes(28, "big")
    adv_bytes = priv_key.public_key().public_numbers().x.to_bytes(28, "big")
    s256_bytes = hashlib.sha256(adv_bytes).digest()

    priv_b64 = base64.b64encode(priv_bytes).decode("ascii")
    adv_b64 = base64.b64encode(adv_bytes).decode("ascii")
    s256_b64 = base64.b64encode(s256_bytes).decode("ascii")

    keys_path = os.path.join(out_dir, f"{prefix}.keys")
    with open(keys_path, "w", encoding="utf-8") as f:
        f.write(f"Private key: {priv_b64}\n")
        f.write(f"Advertisement key: {adv_b64}\n")
        f.write(f"Hashed adv key: {s256_b64}\n")

    devices_path = os.path.join(out_dir, f"{prefix}_devices.json")
    devices = [
        {
            "id": 1,
            "colorComponents": [0, 1, 0, 1],
            "name": prefix.capitalize(),
            "privateKey": priv_b64,
            "icon": "",
            "isDeployed": True,
            "colorSpaceName": "kCGColorSpaceExtendedSRGB",
            "usesDerivation": False,
            "isActive": False,
            "additionalKeys": [],
        }
    ]
    with open(devices_path, "w", encoding="utf-8") as f:
        json.dump(devices, f, indent=2)

    print(f"Opgeslagen: {keys_path}")
    print(f"Opgeslagen: {devices_path}")
    print(f"Advertisement key: {adv_b64}")
    print(f"Hashed adv key:    {s256_b64}")

def main():
    prefix = sys.argv[1] if len(sys.argv) > 1 else "kliko"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else "output"
    generate_keypair(prefix, out_dir)

if __name__ == "__main__":
    main()