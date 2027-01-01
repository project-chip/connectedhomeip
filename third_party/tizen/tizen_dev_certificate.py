#!/usr/bin/env python3

# Copyright (c) 2022 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import argparse
import logging
import os
import secrets
import shlex
import subprocess
import sys
import tempfile

# Absolute path to Tizen Studio CLI tool.
tizen_sdk_root = os.environ["TIZEN_SDK_ROOT"]
tizen_cli = os.path.join(tizen_sdk_root, "tools", "ide", "bin", "tizen")

# Setup basic logging capabilities.
logging.basicConfig(level=logging.DEBUG)


def run(cmd):
    logging.debug("Run: %s", shlex.join(cmd))
    proc = subprocess.Popen(cmd, errors='replace',
                            stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE)
    proc.wait()
    for line in proc.stderr.readlines():
        logging.error("%s", line.rstrip())
    return proc


def read_tizen_sdk_data_dir():
    with open(os.path.join(tizen_sdk_root, "sdk.info")) as f:
        for line in f.readlines():
            if line.startswith("TIZEN_SDK_DATA_PATH"):
                return line.split("=")[1].strip()
    return None


def escape_subject_value(value: str) -> str:
    """Escape a value for `openssl req -subj`, which splits on "/" and "+"."""
    return value.replace("\\", "\\\\").replace("/", "\\/").replace("+", "\\+")


def create_author_certificate(alias: str, password: str,
                              name: str = "", email: str = ""):
    # Not `tizen certificate`: the SDK certificate generator gives every author
    # certificate a fixed expiry of 2027-01-01 and fails after that date.
    # Sign the certificate with the SDK developer CA instead.
    ca_dir = os.path.join(tizen_sdk_root, "tools", "certificate-generator",
                          "certificates", "developer")
    ca_cert = os.path.join(ca_dir, "tizen-developer-ca.cer")
    ca_password = None
    with open(os.path.join(ca_dir, "conf.ini")) as f:
        for line in f.readlines():
            if line.startswith("PASSWD_OF_ISSUER_FOR_DEV="):
                ca_password = line.split("=", 1)[1].strip()
    tizen_sdk_data_dir = read_tizen_sdk_data_dir()
    if not ca_password or not tizen_sdk_data_dir:
        return None

    keystore_dir = os.path.join(tizen_sdk_data_dir, "keystore", "author")
    os.makedirs(keystore_dir, exist_ok=True)
    # Not author.p12, which is the Tizen Studio default and may hold a
    # developer's own author certificate.
    p12 = os.path.join(keystore_dir, alias + ".p12")
    subject = "/CN=" + escape_subject_value(name or alias)
    if email:
        subject += "/emailAddress=" + escape_subject_value(email)

    with tempfile.TemporaryDirectory() as tmp:
        ca_key = os.path.join(tmp, "ca.key")
        key = os.path.join(tmp, "author.key")
        csr = os.path.join(tmp, "author.csr")
        crt = os.path.join(tmp, "author.crt")
        ext = os.path.join(tmp, "author.ext")
        with open(ext, "w") as f:
            f.write("basicConstraints=CA:FALSE\n"
                    "keyUsage=digitalSignature\n"
                    "extendedKeyUsage=codeSigning\n")
        cmds = [
            ["openssl", "pkey", "-in",
             os.path.join(ca_dir, "tizen-developer-ca-privatekey.pem"),
             "-passin", "pass:" + ca_password, "-out", ca_key],
            ["openssl", "req", "-new", "-newkey", "rsa:2048", "-nodes",
             "-keyout", key, "-subj", subject, "-out", csr],
            ["openssl", "x509", "-req", "-in", csr, "-CA", ca_cert,
             "-CAkey", ca_key, "-set_serial", str(secrets.randbits(63)),
             "-days", "3650", "-sha256", "-extfile", ext, "-out", crt],
            ["openssl", "pkcs12", "-export", "-inkey", key, "-in", crt,
             "-certfile", ca_cert, "-name", alias,
             "-passout", "pass:" + password, "-out", p12],
        ]
        for cmd in cmds:
            logging.debug("Run: %s", shlex.join(
                "pass:***" if arg.startswith("pass:") else arg for arg in cmd))
            proc = subprocess.run(cmd, capture_output=True, errors='replace')
            if proc.returncode != 0:
                logging.error("%s", proc.stderr.rstrip())
                return None
    return p12


def check_security_profile(profile):

    # XXX: If Tizen Studio SDK data directory was removed but the config file
    #      was not, Tizen Studio CLI does not create profiles XML file. This
    #      is a workaround to create a dummy XML profiles file so later Tizen
    #      will regenerate it with the correct content.

    tizen_sdk_data_dir = read_tizen_sdk_data_dir()
    if not tizen_sdk_data_dir:
        logging.error("Cannot find Tizen SDK data directory")
        return False

    profiles_xml = os.path.join(tizen_sdk_data_dir, "profile", "profiles.xml")
    if not os.path.exists(profiles_xml):
        os.makedirs(os.path.dirname(profiles_xml), exist_ok=True)
        with open(profiles_xml, "w") as f:
            f.write('<profiles/>')

    cmd = [tizen_cli, "security-profiles", "list", "--name", profile]
    with run(cmd) as proc:
        for line in proc.stdout.readlines():
            line = line.rstrip()
            print(line)
        return proc.wait() == 0


def add_security_profile(profile: str, certificate: str, password: str):
    cmd = [tizen_cli, "security-profiles", "add", "--active",
           "--name", profile, "--author", certificate, "--password", password]
    with run(cmd) as proc:
        for line in proc.stdout.readlines():
            line = line.rstrip()
            print(line)
        return proc.wait() == 0


def update_stamp_file(path: str, message: str):
    if path:
        with open(path, "w") as f:
            f.write(message + "\n")


parser = argparse.ArgumentParser(
    description="Setup Tizen Studio development security profile.")
parser.add_argument(
    '--author-certificate-name', metavar='NAME',
    help="Set author certificate 'name' field.")
parser.add_argument(
    '--author-certificate-email', metavar='EMAIL',
    help="Set author certificate 'email' field.")
parser.add_argument(
    '--author-certificate-password', metavar='PASSWORD', required=True,
    help="Password for author certificate.")
parser.add_argument(
    '--sign-security-profile', metavar='NAME', required=True,
    help="Name of the security profile to add.")
parser.add_argument(
    '--stamp-file', metavar='FILE',
    help="Update the stamp file upon success.")

args = parser.parse_args()

rv = check_security_profile(args.sign_security_profile)
if rv:
    update_stamp_file(args.stamp_file, "Using existing security profile.")
    logging.info("Security profile already exists")
    sys.exit()

cert = create_author_certificate("CHIP",
                                 args.author_certificate_password,
                                 args.author_certificate_name,
                                 args.author_certificate_email)
if not cert:
    logging.error("Failed to create author certificate")
    sys.exit(1)

rv = add_security_profile(args.sign_security_profile, cert,
                          args.author_certificate_password)
if not rv:
    logging.error("Failed to add security profile")
    sys.exit(1)

update_stamp_file(args.stamp_file, "New security profile created.")
sys.exit()
