#!/usr/bin/env python3
"""Build the local install page for the preview: fm1-base's installer, for a
package built in this tree.

The same page tools/site.py ships at install/index.html (fm1-base's
web/installer.html with fm1ports.js, fm1pkg.js and fm1ota.js inlined and the
package's metadata in it), but built beside the preview so `just web` can offer
it: it talks to a real FM-1 over USB-MIDI (WebMIDI, Chrome or Edge), as the
published one does. The package is the tree's own build, dev or release.

    python3 web/install.py [PACKAGE] [VERSION]     (default: app/build/julie-46.fwsc, "dev")

Writes build/web/install/index.html and build/web/firmware/ (the package,
m-bootloader and the licences). The preview links to it (web/build.py); the
install page's "Back to" link points at ../, which the preview's server sends
to /emu/.
"""
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
APP = REPO / "app"
OUT = REPO / "build" / "web"


def base_dir():
    return REPO / "base" if (REPO / "base" / "tools" / "build.py").exists() else REPO.parent / "fm1-base"


def build(base, pkg, version):
    base = Path(base).resolve()
    sys.path.insert(0, str(base / "tools"))
    import make_site as M
    from build import read_conf
    import importlib.util
    spec = importlib.util.spec_from_file_location("julie_site", REPO / "tools" / "site.py")
    site = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(site)

    conf = read_conf(APP / "fm1.toml")
    conf.setdefault("name", APP.name)
    pkg = Path(pkg).resolve()
    raw = pkg.read_bytes()
    product = M.product_of(raw)
    if b"FELUCCA-LOADER-1" not in raw:
        raise SystemExit(f"{pkg}: no Felucca loader in it: build it with `just firmware`")
    for d in ("install", "firmware"):
        (OUT / d).mkdir(parents=True, exist_ok=True)
    name = pkg.name
    shutil.copy(pkg, OUT / "firmware" / name)
    boot = base / "web" / "m-bootloader" / f"fm1-uboot-{M.MBOOT_VERSION}.fwsc"
    boot_name = f"m-bootloader-{M.MBOOT_VERSION}.fwsc"
    shutil.copy(boot, OUT / "firmware" / boot_name)
    shutil.copy(base / "web" / "m-bootloader" / "LICENSE", OUT / "firmware" / "m-bootloader-LICENSE.txt")
    for lic in sorted((base / "LICENSES").glob("*.txt")):
        shutil.copy(lic, OUT / "firmware" / lic.name)

    html = (base / "web" / "installer.html").read_text(encoding="utf-8")
    lib = "\n".join(M.strip_module((base / "web" / f).read_text(encoding="utf-8"))
                    for f in ("fm1ports.js", "fm1pkg.js", "fm1ota.js"))
    meta = json.dumps({"version": version, "product": product, "pkg": "../firmware/" + name,
                       "backup": bool(conf.get("backup")), "res": None,
                       "boot": {"pkg": "../firmware/" + boot_name, "version": M.MBOOT_VERSION,
                                "sha256": hashlib.sha256(boot.read_bytes()).hexdigest()}})
    for mark in ("/*LIB*/", "/*META*/", "/*APP*/"):
        if html.count(mark) != 1:
            raise SystemExit(f"{base}/web/installer.html must contain {mark} once: it changed")
    repo = conf.get("repo", "")
    for key, val in (("RES", conf.get("resources_what", "{{NAME}}'s data")),
                     ("RES_JA", conf.get("resources_what_ja", "{{NAME}} のデータ")),
                     ("NAME", conf["name"]), ("REPO", repo), ("REPO_SHORT", re.sub(r"^https?://", "", repo)),
                     ("LICENSE", conf.get("licence", "MPL-2.0")),
                     ("CREDITS", " " + conf["credits"] if conf.get("credits") else "")):
        html = html.replace("{{" + key + "}}", val)
    page = html.replace("/*LIB*/", lib).replace("/*META*/", meta).replace("/*APP*/", "null")
    for want in (product, name):
        if want not in page:
            raise SystemExit(f"install page does not mention {want}: the page and the package disagree")
    # the install is a USB-MIDI conversation whose answers must come within 2 s (the loader's screen says
    # "USB LOST" otherwise). The page's script is a module, so the preview cannot read its `writing` flag:
    # the flag is mirrored onto the document element, where the preview's frame can watch it and pause its
    # audio (web/build.py, install_watch) so the emulator is not rendering beside the write.
    for flag, setv in (("true", 'document.documentElement.dataset.writing = "1";'),
                       ("false", "delete document.documentElement.dataset.writing;")):
        page, n = re.subn(rf"(?m)^(\s*)writing = {flag};$", rf"\1writing = {flag}; {setv}", page)
        if n != 1:
            raise SystemExit(f"{base}/web/installer.html: expected one `writing = {flag};`: it changed ({n} found)")
    # drop the links this local page has no target for (the backup page), as site.py does
    page = site.prune_nav(page, OUT)
    (OUT / "install" / "index.html").write_text(page, encoding="utf-8")
    print(f"install  {OUT / 'install' / 'index.html'}  ({product}, {name}, {version})")
    return product, name


if __name__ == "__main__":
    pkg = Path(sys.argv[1]) if len(sys.argv) > 1 else APP / "build" / "julie-46.fwsc"
    version = sys.argv[2] if len(sys.argv) > 2 else "dev"
    build(base_dir(), pkg, version)
