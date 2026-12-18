#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Make julie-46's site: the front page and the web installer for a release package, and nothing else.

fm1-base's tools/make_site.py makes the whole site, the browser emulator included, and refuses to run without
APP_DIR/build/emu/app.wasm. julie-46 has no browser preview on purpose: the preview would be the general engine, not
the two-track one this firmware plays. So this script builds the two pages a player needs from fm1-base's own
templates, and checks that the package is one:

  index.html          the front page (app/site/landing.md, {{VERSION}} and {{PKG}} filled in)
  install/index.html  the web installer (fm1-base's web/installer.html, its libraries inlined, the package's
                      metadata in it), which is what fm1.toml's install = points at
  firmware/           the package, m-bootloader (MIT) which the installer offers after it, and the licences
  fonts/              Barlow (SIL OFL), which the installer's page loads
  words/              the screen reader's words, from app/web/words

  python3 tools/site.py PACKAGE VERSION OUT_DIR FM1_BASE_DIR

PACKAGE must be a release build (tools/build.py app --release X.Y): make_site.py's own checks, the identity
(id_prefix + six digits) and Felucca's update loader, are run here too. Nothing is pushed: the workflow does that.
"""
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

APP = Path(__file__).resolve().parents[1] / "app"      # the app dir (this repository's app/)
MBOOT_VERSION = "2.4"          # fm1-base's web/m-bootloader/fm1-uboot-X.Y.fwsc: as make_site.py's


def main(pkg, version, out, base):
    base, out, pkg = Path(base).resolve(), Path(out).resolve(), Path(pkg).resolve()
    sys.path.insert(0, str(base / "tools"))
    import make_site as M          # fm1-base's: the installer's parts, its checks, its m-bootloader version
    from build import read_conf
    app = APP
    conf = read_conf(app / "fm1.toml")
    conf.setdefault("name", app.name)
    raw = pkg.read_bytes()
    product = M.product_of(raw)
    if not re.fullmatch(re.escape(conf.get("id_prefix", "FM-1_0")) + r"\d{6}", product):
        raise SystemExit(f"{pkg}: identity {product!r}: make a release build (tools/build.py app --release X.Y)")
    if b"FELUCCA-LOADER-1" not in raw:
        raise SystemExit(f"{pkg}: no update loader in it")
    name = f"{conf['name'].lower()}-{re.sub(r'[^A-Za-z0-9.-]', '-', version)}.fwsc"
    if out.exists():
        shutil.rmtree(out)
    for d in ("install", "firmware"):
        (out / d).mkdir(parents=True)
    shutil.copy(pkg, out / "firmware" / name)
    boot = base / "web" / "m-bootloader" / f"fm1-uboot-{MBOOT_VERSION}.fwsc"
    boot_name = f"m-bootloader-{MBOOT_VERSION}.fwsc"
    shutil.copy(boot, out / "firmware" / boot_name)
    shutil.copy(base / "web" / "m-bootloader" / "LICENSE", out / "firmware" / "m-bootloader-LICENSE.txt")
    for lic in sorted((base / "LICENSES").glob("*.txt")):      # the package's other parts: the JieLi SDK files
        shutil.copy(lic, out / "firmware" / lic.name)
    # the installer: fm1-base's page, its libraries inlined, the package's metadata in it (make_site.py's assembly)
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
    app_js = (app / conf["install_app"]).read_text(encoding="utf-8") if conf.get("install_app") else "null"
    page = html.replace("/*LIB*/", lib).replace("/*META*/", meta).replace("/*APP*/", app_js)
    (out / "install" / "index.html").write_text(page, encoding="utf-8")
    for want in (product, version, name):
        if want not in page:
            raise SystemExit(f"install/index.html does not mention {want}: the page and the package disagree")
    for line in (f'"product": "{product}"', f'"pkg": "../firmware/{name}"'):
        if line not in page:
            raise SystemExit(f"install/index.html: no {line}: the page and the package disagree")
    # the front page (a complete page; its images beside it), as make_site.py's
    landing = app / "site" / "landing.md"
    if not landing.exists():
        raise SystemExit(f"no {landing}: the site's front page")
    filled = out / "_landing.md"
    filled.write_text(landing.read_text(encoding="utf-8").replace("{{VERSION}}", version).replace("{{PKG}}", name),
                      encoding="utf-8")
    M.page(filled, out / "index.html", conf, True)
    filled.unlink()
    if (app / "site" / "img").is_dir():
        shutil.copytree(app / "site" / "img", out / "img")
    shutil.copytree(base / "web" / "fonts", out / "fonts", dirs_exist_ok=True)
    if (app / "web" / "words").is_dir():
        shutil.copytree(app / "web" / "words", out / "words")
    (out / ".nojekyll").write_text("", encoding="utf-8")
    print(f"site: {out}: index.html, install/ ({product}), firmware/{name} ({len(raw)} B), firmware/{boot_name}, "
          f"fonts/, {'words/' if (out / 'words').is_dir() else ''} (no emu/: this firmware has no browser preview)")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    main(*sys.argv[1:5])
