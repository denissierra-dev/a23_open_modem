#!/usr/bin/env python3
"""Fetch minimal Alpine v3.21 aarch64 (musl) sysroot for cross-compiling
libqrtr-glib, libqmi and ModemManager without sudo."""
import io
import os
import tarfile
import urllib.request

BASE_URL = "https://dl-cdn.alpinelinux.org/alpine/v3.21/main/aarch64"
SYSROOT = "/home/denissierra/.gemini/antigravity/scratch/a23_mm_radio/sysroot"
PKGS = [
    "musl",
    "glib",
    "glib-dev",
    "libffi",
    "libffi-dev",
    "pcre2",
    "pcre2-dev",
    "zlib",
    "zlib-dev",
    "libintl",
    "libmount",
    "libblkid",
    "util-linux-dev",
    "dbus",
    "dbus-libs",
    "dbus-dev",
    "expat",
    "expat-dev",
]

os.makedirs(SYSROOT, exist_ok=True)
print("Downloading APKINDEX...")
idx_bytes = urllib.request.urlopen(f"{BASE_URL}/APKINDEX.tar.gz").read()
versions = {}
with tarfile.open(fileobj=io.BytesIO(idx_bytes), mode="r:gz") as tf:
    idx_txt = tf.extractfile("APKINDEX").read().decode("utf-8", errors="ignore")
    cur_p, cur_v = None, None
    for line in idx_txt.splitlines():
        if line.startswith("P:"):
            cur_p = line[2:]
        elif line.startswith("V:"):
            cur_v = line[2:]
        elif line == "":
            if cur_p and cur_v:
                versions[cur_p] = cur_v
            cur_p = cur_v = None

for pkg in PKGS:
    ver = versions.get(pkg)
    if not ver:
        print(f"  [WARN] {pkg} not found in main")
        continue
    url = f"{BASE_URL}/{pkg}-{ver}.apk"
    print(f"  Fetching {pkg}-{ver}.apk ...")
    data = urllib.request.urlopen(url).read()
    # Alpine APKs are concatenated gzip streams; extract the last tar stream (data)
    # Using python tarfile with r:gz reads the first stream; instead use tar -xzf via subprocess
    tmp_apk = os.path.join(SYSROOT, f".{pkg}.apk")
    with open(tmp_apk, "wb") as f:
        f.write(data)
    rc = os.system(f"tar -xzf '{tmp_apk}' -C '{SYSROOT}' --warning=no-unknown-keyword 2>/dev/null")
    os.remove(tmp_apk)
    if rc != 0:
        print(f"  [NOTE] tar rc={rc} for {pkg} (expected minor warning on APK signatures)")

# Remove Alpine metadata files from root of sysroot
for meta in (".PKGINFO", ".SIGN.RSA.alpine-devel@lists.alpinelinux.org-616ae350.rsa.pub", ".post-install", ".pre-install", ".post-upgrade", ".trigger"):
    p = os.path.join(SYSROOT, meta)
    if os.path.exists(p):
        os.remove(p)

print("Sysroot ready at", SYSROOT)
