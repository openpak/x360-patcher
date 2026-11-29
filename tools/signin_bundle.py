#!/usr/bin/env python3
"""Validate public console provisioning and emit a local build-only C header.

Requires cryptography. No private key is accepted or included in the output.
The request must already have been independently approved by the operator.
"""
import argparse
import hashlib
from pathlib import Path
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa, utils


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("request", "certificate", "ca-public", "macs-public", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--approved-retail-sha256", required=True)
    args = parser.parse_args()
    request = args.request.read_bytes()
    issued = args.certificate.read_bytes()
    macs = args.macs_public.read_bytes()
    if len(request) != 576 or request[:8] != b"OPXE\0\0\0\2":
        raise ValueError("enrollment v2 request required")
    retail = request[24:448]
    if hashlib.sha256(retail).hexdigest() != args.approved_retail_sha256.lower():
        raise ValueError("retail certificate differs from operator approval")
    if len(issued) != 424 or issued[:2] != b"\x01\xa8" or issued[:40] != retail[:40]:
        raise ValueError("issued certificate identity mismatch")
    modulus = b"".join(retail[i:i+8] for i in range(160, 39, -8))
    if issued[40:168] != modulus:
        raise ValueError("issued certificate changed the console key")
    exponent = int.from_bytes(issued[36:40], "big")
    if exponent != 65537 or int.from_bytes(modulus, "big").bit_length() != 1024:
        raise ValueError("unsupported console public key")
    public = rsa.RSAPublicNumbers(exponent, int.from_bytes(modulus, "big")).public_key()
    digest = hashlib.sha1(b"OPENPAK-X360-ENROLL-2" + request[8:24] + retail).digest()
    public.verify(request[448:][::-1], digest, padding.PKCS1v15(), utils.Prehashed(hashes.SHA1()))
    ca = serialization.load_pem_public_key(args.ca_public.read_bytes())
    ca.verify(issued[168:], issued[:168],
              padding.PSS(mgf=padding.MGF1(hashes.SHA1()), salt_length=10), hashes.SHA1())
    if len(macs) != 272 or macs[:16] != bytes.fromhex("00000020000100010000000000000000"):
        raise ValueError("unsupported MACS public key format")
    lines = ["/* Generated public provisioning; local build only. */",
             '#include "signin_hooks.h"', "static const SigninProvisioning signin_provisioning = {"]
    for field, data in (("retail_certificate", retail), ("issued_certificate", issued),
                        ("macs_public_key", macs)):
        lines.append("    ." + field + " = {")
        for i in range(0, len(data), 16):
            lines.append("        " + ", ".join(f"0x{x:02x}" for x in data[i:i+16]) + ",")
        lines.append("    },")
    lines.append("};\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text("\n".join(lines))
    print("Verified enrollment proof and issued CA signature; generated public provisioning header")


if __name__ == "__main__":
    main()
