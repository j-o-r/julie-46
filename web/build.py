#!/usr/bin/env python3
"""julie-46's browser preview, built with zig.

The same thing fm1-base's `tools/build.py app --web` builds - the host
simulator (host/plat_host.c: the whole app, UI and sound, against a
simulated FM-1) compiled to WebAssembly - but compiled and linked by
`zig cc -target wasm32-wasi` instead of emcc, so this tree needs zig and
nothing else. fm1-base is read, never written: its fm1.toml reader, its
generators, its emulator page, worklet and parts are used as they are,
and its build.py is imported as a library for them.

    python3 web/build.py [FM1_BASE_DIR]

Output in build/web/, the layout fm1-base's page and make_site.py give it:

  emu/app.wasm      the app: app/fm1.toml's o2 units and dsp/engine, linked
  emu/index.html    fm1-base's page, {{NAME}} and the panel filled in
  emu/worklet.js    fm1-base's AudioWorklet, the parts it loads
  fonts/            Barlow (SIL OFL), the page's ../fonts/fonts.css
  words/            the screen reader's words, the page's ../words/

Then `just web` serves it (web/serve.py).
"""
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
APP = REPO / "app"
OUT = REPO / "build" / "web"

ZIG = os.environ.get("ZIG", "zig")
TARGET = ["-target", "wasm32-wasi"]

# fm1-base's own link line for the emulator (tools/build.py build_web): the same
# flags, with the Emscripten -s spellings written as the wasm-ld ones zig takes.
LINK_WL = ["-mexec-model=reactor", "-Wl,--no-entry", "-Wl,--export-dynamic",
           "-Wl,--initial-memory=33554432", "-Wl,-z,stack-size=1048576"]


def base_module(base):
    """fm1-base's tools/build.py with its globals set as main() sets them, so its
    fm1.toml reader, generators, opt_flags, emu_parts and emu_parts_out work: read only."""
    base = Path(base).resolve()
    sys.path.insert(0, str(base / "tools"))
    import build as B
    B.SRC = base
    B.APP = APP
    B.OUT = APP / "build"
    B.GEN = B.OUT / "gen"
    B.LDR = B.OUT / "loader"
    B.ROOT = Path(os.path.commonpath([B.SRC, APP]))
    B.CONF = B.read_conf(APP / "fm1.toml")
    B.NAME = B.CONF.get("name", APP.name).lower()
    B.BLE = bool(B.CONF.get("ble"))
    B.OWN = B.WIFI = B.WIFI_OWN = B.CPU2 = B.LINK = B.WIFI_AP = False
    B.BSP = base / "bsp"            # (build_id hashes bsp/chip: the device and this build must agree)
    B.VERSION = None                # (a dev build: build_id hashes the sources and no version)
    return B


def build_device(B, bid):
    """the FM-1 package from these same sources (fm1-base's own build, the JieLi toolchain): the package the
    Install panel writes, made in the same run as the preview so the two cannot drift. Returns the package, or
    None when the toolchain is not here (the preview then uses whatever package is in app/build)."""
    r = subprocess.run([sys.executable, str(B.SRC / "tools" / "build.py"), str(APP)], capture_output=True, text=True)
    if r.returncode:
        why = (r.stderr or r.stdout).strip().splitlines()[-1:] or ["failed"]
        if "JIELI_TOOLCHAIN" in (r.stderr or ""):
            print(f"install  no JieLi toolchain ({why[0]}): the preview keeps the last package in "
                  "app/build/*.fwsc (fm1-base's tools/setup_toolchain.sh installs it)")
            return None
        sys.stderr.write(r.stderr)
        raise SystemExit("web: the device build failed: the preview and the package must come from one tree")
    m = re.search(r"^build\s+([0-9A-F]{8})\b", r.stdout, re.M)
    got = int(m.group(1), 16) if m else None
    if got is not None and got != bid:
        raise SystemExit(f"web: the device build says {got:08X} and the preview {bid:08X}: "
                         "they were not made from the same sources")
    for line in r.stdout.splitlines():
        if line.startswith(("package", "build", "app ")):
            print("  " + line.strip())
    return latest_package()


def latest_package():
    """the tree's newest package (app/build/*.fwsc), what the Install panel writes"""
    pkgs = sorted((APP / "build").glob("*.fwsc"), key=lambda p: p.stat().st_mtime)
    return pkgs[-1] if pkgs else None


def package_version(pkg, app_name):
    """"0.1" for julie-46-0.1.fwsc, "dev" for julie-46.fwsc: the name's tail after the app's own"""
    stem = pkg.name[: -len(".fwsc")]
    tail = stem[len(app_name) + 1:] if stem.startswith(app_name + "-") else ""
    return tail or "dev"


def package_stale(pkg):
    """a source newer than the package: it is not what the tree builds now"""
    newest = max((p.stat().st_mtime for d in ("app", "dsp/engine")
                  for p in (REPO / d).rglob("*")
                  if p.suffix in (".c", ".h") and "build" not in p.relative_to(REPO / d).parts), default=0.0)
    return newest > pkg.stat().st_mtime


def install_panel(pkg, product, name, app_name, bid):
    """the preview's Install panel: fm1-base's installer in an iframe, its own document (its ids and its
    WebMIDI do not meet the preview's), the same page the site publishes at install/"""
    stale = (" <strong>It is older than the sources here: run `just firmware` first.</strong>"
             if package_stale(pkg) else "")
    return (f'<details class="speak" id="install-fm1">\n'
            f'  <summary><h2>Install on an FM-1</h2></summary>\n'
            f'  <p>Writes <code>{name}</code> (identity {product}, {package_version(pkg, app_name)}, build '
            f'<code>{bid:08X}</code>) to an FM-1 on USB, over USB-MIDI, with the installer the site publishes. '
            f'Chrome or Edge; the browser asks once to allow MIDI.{stale}</p>\n'
            f'  <p class="note">The preview above is the simulator, this panel is the real unit. Its sound '
            f'pauses while a write runs: the FM-1&rsquo;s update loader gives up if the host is silent for 2 s, '
            f'and the emulator rendering at 44 kHz beside the write is the slowest thing on this page.</p>\n'
            f'  <iframe id="installframe" title="Install {product} on an FM-1" src="../install/" allow="midi" '
            f'style="width:100%;height:36rem;border:1px solid var(--rule);border-radius:10px;background:#faf4e8">'
            f'</iframe>\n'
            f'</details>\n')




# the preview's audio pauses while the install panel writes: fm1-base's update loader shows "USB LOST" and
# stops taking the write when the host has been silent 2 s (bsp/loader/ldr_screen.c SCR_LOST_POLLS); a 44 kHz
# worklet plus its 30 fps screen redraw on the same thread is what makes a slow answer slow enough. The
# installer page flags its own `writing` on its document element (web/install.py); this watches it and
# suspends the emulator's AudioContext, which stops the worklet rendering altogether (not just quiet: the
# device is not stepped at all while the write runs).
INSTALL_WATCH = """<script>
(() => {
  const frame = document.getElementById("installframe");
  if (!frame) return;
  let writing = false, tick = null, paused = false, wasStatus = null;
  const statusEl = document.getElementById("status");
  // the emulator's own AudioWorkletNode (the preview's top-level let). Two rules keep this honest:
  // only a context we suspended is one we resume (never fight the browser's autoplay policy), and the
  // worklet must not be suspended before it has finished starting: switchOn() awaits its "ready", and a
  // suspended worklet never gets there.
  const booted = () => document.getElementById("start").hidden;
  function apply() {
    if (!node) return;
    const ac = node.context;
    if (writing) {
      if (!booted() || paused || ac.state !== "running") return;
      paused = true;
      ac.suspend();
      if (statusEl) { wasStatus = statusEl.textContent; statusEl.textContent = "Paused while the FM-1 is written."; }
    } else if (paused) {
      paused = false;
      if (ac.state === "suspended") ac.resume();
      if (statusEl && wasStatus !== null) { statusEl.textContent = wasStatus; wasStatus = null; }
    }
  }
  function set(w) {
    w = !!w;
    if (w === writing) return;
    writing = w;
    if (w) {
      document.documentElement.dataset.installing = "1";
      apply();
      tick = setInterval(apply, 500);        // switched on mid-write: caught here
    } else {
      delete document.documentElement.dataset.installing;
      clearInterval(tick); tick = null;
      apply();
    }
  }
  function watch() {
    let d = null;
    try { d = frame.contentDocument; } catch (_) { return; }
    if (!d || !d.documentElement) return;    // not loaded yet: the load event calls again
    set(d.documentElement.dataset.writing === "1");
    new MutationObserver(() => set(d.documentElement.dataset.writing === "1"))
      .observe(d.documentElement, { attributes: true, attributeFilter: ["data-writing"] });
  }
  frame.addEventListener("load", watch);
  watch();
})();
</script>"""


def run(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stderr)
        raise SystemExit(f"web: {what} failed")
    return r


def main(base):
    if shutil.which(ZIG) is None:
        raise SystemExit(f"web: no {ZIG} on PATH: this build uses zig, not Emscripten (ZIG=path to override)")
    B = base_module(base)
    B.generate()                     # the fonts, the words, tools/float_src.py -> app/build/gen/src

    web_inc = [f"-I{d}" for d in (B.SRC / "host", B.SRC / "device", B.SRC / "include", B.SRC / "lib",
                                  APP, B.GEN, *(APP / d for d in B.CONF.get("include", [])))]
    common = ["-O2", "-ffp-contract=off", "-std=gnu99", "-w", "-DPLAT_HOST", "-DPLAT_WEB",
              *B.opt_flags(), *B.CONF.get("web_cflags", []), *web_inc]

    out = OUT / "emu"
    o2 = out / "o2"
    o2.mkdir(parents=True, exist_ok=True)
    extra = [*B.CONF.get("o2_cflags", []),
             *[a for h in B.CONF.get("o2_include", []) for a in ("-include", str((APP / h).resolve()))],
             *B.slot_flags()]
    objs = []
    for f in B.o2_files():
        o = o2 / (B.unit_name(f) + ".o")
        run([ZIG, "cc", *TARGET, *common, *extra, f"-I{f.parent}", "-c", str(f), "-o", str(o)],
            f"{f.relative_to(APP)}")
        objs.append(str(o))

    web_objs = []
    for u in B.CONF.get("web", []):
        files = sorted(APP.glob(u)) if any(ch in u for ch in "*?[") else [APP / u]
        for f in files:
            o = out / "web" / ("web_" + "_".join(f.relative_to(APP).with_suffix("").parts) + ".o")
            o.parent.mkdir(parents=True, exist_ok=True)
            run([ZIG, "cc", *TARGET, *common, f"-I{f.parent}", "-c", str(f), "-o", str(o)],
                f"{f.relative_to(APP)}")
            web_objs.append(str(o))

    # the same source fingerprint the device build stamps (fm1-base build_id: the app's, fm1-base's and
    # felucca-bsp's chip/ sources, hashed): the preview in the browser and the package the Install panel
    # writes are made from one tree and say so. build_host() passes it and build_web() did not.
    bid = B.build_id()
    parts = B.emu_parts()
    link = [ZIG, "cc", *TARGET, "-O2", "-ffp-contract=off", "-std=gnu99", "-w",
            "-DPLAT_HOST", "-DPLAT_WEB", *B.opt_flags(), f"-DFM1B_BUILD={bid:#010x}u",
            *(f"-DFM1B_EMU_{p.upper()}=1" for p in parts),
            *(["-DFM1B_BLE=1"] if B.BLE else []),
            *(["-DFM1B_BLE_CENTRAL=1"] if B.BLE and B.CONF.get("ble_central") else []),
            *B.CONF.get("web_cflags", []), *web_inc, *LINK_WL,
            "-o", str(out / "app.wasm"), str(B.SRC / "web" / "emu" / "emu_web.c"),
            *(str(f) for u in B.CONF.get("web_link", [])
              for f in (sorted(APP.glob(u)) if any(ch in u for ch in "*?[") else [APP / u])),
            *objs, *web_objs]
    run(link, "linking app.wasm")

    # the page: fm1-base's, {{NAME}} and the panel filled in
    page = (B.SRC / "web" / "emu" / "index.html").read_text(encoding="utf-8")
    page = (page.replace("{{NAME}}", B.CONF.get("name", B.NAME)).replace("{{ID}}", B.NAME)
            .replace("{{PANEL_JS}}", re.sub(r"^export\s+", "", (B.SRC / "web" / "fm1panel.js").read_text(encoding="utf-8"), flags=re.M)))
    # the install page for this tree's package, and the panel on the preview that opens it. The package is
    # built here too (same sources, same run): one `just web` makes the preview and what it can install.
    pkg = build_device(B, bid)
    fresh = pkg is not None             # built here: it must match the preview, and it does (checked above)
    if not fresh:
        pkg = latest_package()          # no toolchain: the last package, and the panel says it may be old
    if pkg:
        spec = importlib.util.spec_from_file_location("julie_install", HERE / "install.py")
        inst = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(inst)
        product, name = inst.build(B.SRC, pkg, package_version(pkg, B.CONF.get("name", B.NAME).lower()))
        if fresh and package_stale(pkg):
            raise SystemExit(f"web: {pkg.name} is older than the sources: it was not built from this tree")
        if page.count("</main>") != 1:
            raise SystemExit(f"{B.SRC}/web/emu/index.html: no single </main>: it changed")
        page = page.replace("</main>", install_panel(pkg, product, name, B.CONF.get("name", B.NAME).lower(), bid) + "</main>", 1)
        if page.count("</body>") != 1:
            raise SystemExit(f"{B.SRC}/web/emu/index.html: no single </body>: it changed")
        page = page.replace("</body>", INSTALL_WATCH + "\n</body>", 1)
        print(f"install  {pkg.name} -> ../install/ (the preview's Install panel)")
    else:
        print("install  no app/build/*.fwsc: the Install panel is off (run `just firmware`)")
    (out / "index.html").write_text(page, encoding="utf-8")
    shutil.copy(B.SRC / "web" / "emu" / "worklet.js", out / "worklet.js")
    B.emu_parts_out(out, parts)

    # the page's ../fonts and ../words (APP_DIR/web/words), as make_site.py lays them out
    shutil.copytree(B.SRC / "web" / "fonts", OUT / "fonts", dirs_exist_ok=True)
    if (APP / "web" / "words").is_dir():
        shutil.copytree(APP / "web" / "words", OUT / "words", dirs_exist_ok=True)
    found = [p / "fm1-reader" / "web" for b in (B.SRC.parent, APP.parent.parent) for p in (b, b / "fm1-parent")
             if (p / "fm1-reader" / "web").is_dir()]
    found += [p for p in (B.SRC / ".toolchain" / "fm1-reader" / "web", APP.parent.parent / ".toolchain" / "fm1-reader" / "web") if p.is_dir()]
    reader = Path(os.environ.get("FM1_READER", found[0] if found else B.SRC.parent / "fm1-reader" / "web"))
    if (reader / "words.js").exists() and (reader / "espeak" / "espeak.wasm").exists():
        (out / "reader" / "espeak").mkdir(parents=True, exist_ok=True)
        for f in ("words.js", "tts.js", "tts_worker.js"):
            shutil.copy(reader / f, out / "reader" / f)
        for f in ("espeak.js", "espeak.wasm", "LICENSE", "README.md"):
            shutil.copy(reader / "espeak" / f, out / "reader" / "espeak" / f)
    else:
        print(f"web      no fm1-reader at {reader}: the screen is read as plain text, without its voice (set FM1_READER)")

    print(f"web      {OUT}  ({(out / 'app.wasm').stat().st_size} B wasm, parts: {' '.join(parts) or 'none'})")
    return 0


if __name__ == "__main__":
    base = Path(sys.argv[1]) if len(sys.argv) > 1 else (REPO / "base" if (REPO / "base" / "tools" / "build.py").exists() else REPO.parent / "fm1-base")
    raise SystemExit(main(base))
