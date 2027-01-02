#!/usr/bin/env python3
# Copyright (c) Charles J. Cliffe
# SPDX-License-Identifier: GPL-2.0+
"""Build CubicSDR from this checkout: dependencies, configure, build, package.

Layout: third-party sources live under build/deps/src, everything installs
into the build/deps prefix, and stamp files under build/deps/stamps record
completed steps so reruns skip finished work. Pass --dry-run to preview the
full command sequence without running anything.
"""
import argparse
import glob
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))

SOAPY_TAG = "soapy-sdr-0.8.1"
SOAPY_URL = "https://github.com/pothosware/SoapySDR.git"
LIQUID_URL = "https://github.com/jgaeddert/liquid-dsp.git"
LIQUID_TAG = "v1.8.3"
# liquid-dsp's configure probes the build host's CPU and compiles every
# source file for it, so packages built on an AVX-512 runner crash with
# SIGILL on other machines. Cap x86 at SSE4.1; other targets ignore these.
LIQUID_PORTABLE_FLAGS = ["ax_cv_have_avx_ext=no", "ax_cv_have_avx2_ext=no",
                         "ax_cv_have_avx512f_ext=no"]
WSJTX_URL = "https://github.com/cjcliffe/libwsjtx.git"
WSJTX_TAG = "v0.3.3"
HAMLIB_VERSION = "4.7.2"
HAMLIB_URL = (
    "https://github.com/Hamlib/Hamlib/releases/download/"
    + HAMLIB_VERSION
    + "/hamlib-%s-"
    + HAMLIB_VERSION
    + ".zip"
)
LINUXDEPLOY_RELEASE = "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous"


def linuxdeploy_asset(machine=None):
    """linuxdeploy AppImage file name matching the host architecture."""
    if machine is None:
        machine = platform.machine()
    if machine in ("aarch64", "arm64", "ARM64"):
        tag = "aarch64"
    elif machine.startswith("arm"):
        tag = "armhf"
    elif machine in ("i386", "i686"):
        tag = "i386"
    else:
        tag = "x86_64"
    return "linuxdeploy-%s.AppImage" % tag


def log(text):
    """Print a build step immediately; unbuffered so CI logs stay ordered."""
    print(text, flush=True)


def run(cmd, cwd=None, env=None, dry_run=False):
    """Echo then execute a command; extra env entries merge over os.environ."""
    log("+ %s" % " ".join(cmd))
    if dry_run:
        return
    merged = dict(os.environ)
    if env:
        merged.update(env)
    subprocess.run(cmd, cwd=cwd or ROOT, env=merged, check=True)


def require(prog, dry_run=False):
    """Abort unless prog is on PATH; in dry-run just note that it is needed."""
    if shutil.which(prog) is None:
        if dry_run:
            log("would require tool '%s'" % prog)
        else:
            sys.exit("error: required tool '%s' not found on PATH" % prog)


def download(url, dest, dry_run=False, retries=3):
    """Fetch url to dest, resuming-safe via a .part file; skip if dest exists.

    Sends a browser User-Agent: some hosts (SDRplay's file manager
    included) reject urllib's default with 403.
    """
    if os.path.exists(dest):
        log("have %s; skipping download" % dest)
        return
    log("+ download %s" % url)
    if dry_run:
        return
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    for attempt in range(retries):
        try:
            request = urllib.request.Request(
                url, headers={"User-Agent": "Mozilla/5.0"})
            with urllib.request.urlopen(request) as response, \
                    open(dest + ".part", "wb") as handle:
                shutil.copyfileobj(response, handle)
            os.replace(dest + ".part", dest)
            return
        except Exception as error:
            log("download attempt %d failed: %s" % (attempt + 1, error))
    sys.exit("error: download failed after %d attempts: %s" % (retries, url))


VS_VERSION = 18


def vs_generator():
    """CMake generator matching the selected Visual Studio version."""
    if VS_VERSION == 17:
        return "Visual Studio 17 2022"
    return "Visual Studio 18 2026"


def vs_platform_toolset():
    """MSBuild platform toolset of the selected Visual Studio version."""
    if VS_VERSION == 17:
        return "v143"
    return "v145"


def vs_install_root(what):
    """Newest Visual Studio installation path via vswhere."""
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", ""),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    if os.path.exists(vswhere):
        root = subprocess.run(
            [vswhere, "-latest", "-property", "installationPath"],
            capture_output=True, text=True).stdout.strip()
        if root:
            return root
    sys.exit("error: %s not found; install the MSVC C++ workload or "
             "run from a Visual Studio Developer shell" % what)


def vs_file(parts, what):
    """Locate a Visual Studio tool via vswhere; newest match wins."""
    matches = sorted(glob.glob(os.path.join(vs_install_root(what), *parts)))
    if matches:
        return matches[-1]
    sys.exit("error: %s not found; install the MSVC C++ workload or "
             "run from a Visual Studio Developer shell" % what)


def msvc_lib_exe():
    """Path to lib.exe for building import libraries from .def files."""
    return vs_file(("VC", "Tools", "MSVC", "*", "bin", "Hostx64", "x64",
                    "lib.exe"), "lib.exe")


def prefer_vs_cmake():
    """Put Visual Studio's bundled CMake first on PATH (Windows).

    A system CMake predates new VS generators; the copy bundled with
    the newest VS install always matches the configured generator.
    """
    if os.name != "nt":
        return
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", ""),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    if not os.path.exists(vswhere):
        return
    root = subprocess.run(
        [vswhere, "-latest", "-property", "installationPath"],
        capture_output=True, text=True).stdout.strip()
    bindir = os.path.join(root, "Common7", "IDE", "CommonExtensions",
                          "Microsoft", "CMake", "CMake", "bin")
    if root and os.path.isfile(os.path.join(bindir, "cmake.exe")):
        os.environ["PATH"] = bindir + os.pathsep + os.environ.get("PATH", "")
        log("using Visual Studio CMake from %s" % bindir)


def vsdevcmd_env(arch, dry_run=False):
    """Capture a Visual Studio Developer-shell environment for arch.

    Ninja-based builds need the MSVC/SDK tools (rc, mt, link, lib)
    that only a developer shell puts on PATH; CMake's own VS
    discovery does not cover them. Returns the full captured
    environment for run(); empty during a dry run. Captured keys are
    folded to the parent's case so run()'s merge overrides instead of
    duplicating case-variant entries.
    """
    if dry_run:
        return {}
    bat = os.path.join(vs_install_root("VsDevCmd.bat"),
                       "Common7", "Tools", "VsDevCmd.bat")
    vc_arch = "amd64" if arch == "x64" else "x86"
    try:
        out = subprocess.run(
            '"%s" -arch=%s -host_arch=amd64 >nul && set' % (bat, vc_arch),
            shell=True, capture_output=True, text=True, check=True).stdout
    except subprocess.CalledProcessError:
        sys.exit("error: VsDevCmd.bat failed; repair the Visual Studio install")
    env = {}
    for line in out.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            env[key] = value
    parent_keys = {key.lower(): key for key in os.environ}
    for key in list(env):
        parent = parent_keys.get(key.lower())
        if parent is not None and parent != key:
            env[parent] = env.pop(key)
    return env


def vs_llvm_dir():
    """VS-bundled LLVM directory; the only supported clang toolchain."""
    root = os.path.join(vs_install_root("Visual Studio"),
                        "VC", "Tools", "Llvm")
    exe = os.path.join(root, "x64", "bin", "clang-cl.exe")
    if os.path.isfile(exe):
        return root
    sys.exit("error: VS clang-cl not found; add 'C++ Clang Compiler for "
             "Windows' in the VS Installer")


def msbuild_exe(dry_run=False):
    """Path to msbuild.exe, or its bare name when only previewing."""
    if dry_run:
        return "msbuild"
    return vs_file(("MSBuild", "Current", "Bin", "amd64", "msbuild.exe"),
                   "msbuild.exe")


def devenv_exe(dry_run=False):
    """Path to devenv.com, used only for one-off .sln upgrades."""
    if dry_run:
        return "devenv"
    return vs_file(("Common7", "IDE", "devenv.com"), "devenv")


def msbuild_sln(sln, config, arch, dry_run=False, upgrade=False):
    """Build a vendored Visual Studio solution in place."""
    cmd = [msbuild_exe(dry_run), sln, "/p:Configuration=%s" % config,
           "/p:Platform=%s" % arch]
    if upgrade:
        run([devenv_exe(dry_run), "/Upgrade", sln], dry_run=dry_run)
        cmd.append("/p:PlatformToolset=%s" % vs_platform_toolset())
    run(cmd, dry_run=dry_run)


def unzip_staged(tarball, dest, dry_run=False):
    """Extract a zip, collapsing a single top-level directory when present."""
    if os.path.isdir(dest):
        return
    if dry_run:
        log("+ extract %s" % tarball)
        return
    stage = dest + ".stage"
    shutil.rmtree(stage, ignore_errors=True)
    with zipfile.ZipFile(tarball) as archive:
        archive.extractall(stage)
    entries = os.listdir(stage)
    if len(entries) == 1 and os.path.isdir(os.path.join(stage, entries[0])):
        shutil.move(os.path.join(stage, entries[0]), dest)
    else:
        shutil.move(stage, dest)
    shutil.rmtree(stage, ignore_errors=True)


def cmake_build(src, build, config, jobs, prefix, arch=None, extra=None,
                dry_run=False, env=None):
    """Configure, build, and install one CMake project into the prefix."""
    cmd = ["cmake", "-S", src, "-B", build,
           "-DCMAKE_BUILD_TYPE=%s" % config,
           "-DCMAKE_INSTALL_PREFIX=%s" % prefix] + (extra or [])
    if arch:
        cmd += ["-G", vs_generator(), "-A", arch]
    run(cmd, dry_run=dry_run, env=env)
    cmd = ["cmake", "--build", build]
    if arch:
        cmd += ["--config", config]
    cmd += ["--parallel", str(jobs)] if arch else ["-j", str(jobs)]
    run(cmd, dry_run=dry_run, env=env)
    cmd = ["cmake", "--install", build]
    if arch:
        cmd += ["--config", config]
    run(cmd, dry_run=dry_run, env=env)


# Every SoapySDR module this script knows how to build. netsdr is excluded
# from the default set because it hangs device enumeration; uhd is excluded
# because few users have the hardware and its build is very long.
SUPPORTED_MODULES = ["audio", "remote", "redpitaya", "netsdr",
                     "rtlsdr", "airspy", "airspyhf", "hackrf",
                     "limesuite", "bladerf", "pluto", "uhd", "sdrplay"]
BOOST_VERSION = "1.84.0"
BOOST_MSVC = "14.3"
UHD_TAG = "v4.6.0.0"
XML2_VERSION = "2.13.5"
DEFAULT_OPT_OUT = {"netsdr",  # hangs device enumeration
                   "uhd"}  # rare hardware, very long build; opt in explicitly
DEFAULT_MODULES = [name for name in SUPPORTED_MODULES
                   if name not in DEFAULT_OPT_OUT]
# Module key to Soapy source repo and CMake project name. Shared by the
# Windows and Linux module builders; per-module configure flags live in
# each builder's local libs table.
SOAPY_REPOS = {
    "audio": "https://github.com/pothosware/SoapyAudio.git",
    "remote": "https://github.com/pothosware/SoapyRemote.git",
    "redpitaya": "https://github.com/pothosware/SoapyRedPitaya.git",
    "netsdr": "https://github.com/pothosware/SoapyNetSDR.git",
    "rtlsdr": "https://github.com/pothosware/SoapyRTLSDR.git",
    "airspy": "https://github.com/pothosware/SoapyAirspy.git",
    "airspyhf": "https://github.com/pothosware/SoapyAirspyHF.git",
    "hackrf": "https://github.com/pothosware/SoapyHackRF.git",
    "bladerf": "https://github.com/pothosware/SoapyBladeRF.git",
    "pluto": "https://github.com/pothosware/SoapyPlutoSDR.git",
    "uhd": "https://github.com/pothosware/SoapyUHD.git",
    "sdrplay": "https://github.com/pothosware/SoapySDRPlay3.git",
}
SOAPY_NAMES = {
    "audio": "SoapyAudio", "remote": "SoapyRemote",
    "redpitaya": "SoapyRedPitaya", "netsdr": "SoapyNetSDR",
    "rtlsdr": "SoapyRTLSDR", "airspy": "SoapyAirspy",
    "airspyhf": "SoapyAirspyHF", "hackrf": "SoapyHackRF",
    "bladerf": "SoapyBladeRF", "pluto": "SoapyPlutoSDR",
    "uhd": "SoapyUHD", "sdrplay": "SoapySDRPlay3",
}
SDRPLAY_API_VERSION = "3.15"
# Vendor API installers. The wpdmdl IDs are permanent download slots,
# but SDRplay reissues them when a package is re-uploaded: a 404 here
# means re-scrape https://sdrplay.com/hardware-api/ for fresh IDs.
SDRPLAY_API_URLS = {
    "windows": "https://sdrplay.com/download/hardware-api-windows/?wpdmdl=1905",
    "linux": "https://sdrplay.com/download/hardware-api-linux/?wpdmdl=1906",
    "macos": "https://sdrplay.com/download/hardware-api-macos/?wpdmdl=1907",
}
# Unpacks Inno Setup installers without admin rights or a service
# install; only the headers and library are needed to build and ship.
INNOEXTRACT_URL = ("https://constexpr.org/innoextract/files/"
                   "innoextract-1.9-windows.zip")


def selected_modules(spec):
    """Resolve a --modules value to an ordered module key list."""
    if spec == "default":
        return list(DEFAULT_MODULES)
    if spec == "all":
        return list(SUPPORTED_MODULES)
    if spec == "none":
        return []
    selected = spec.split(",")
    for name in selected:
        if name not in SUPPORTED_MODULES:
            sys.exit("error: unknown module '%s' (supported: %s)" % (
                name, ", ".join(SUPPORTED_MODULES)))
    return selected


def digital_lab_flag(args):
    """Extra configure define enabling the digital-lab modems and console."""
    return ["-DENABLE_DIGITAL_LAB=ON"] if args.digital_lab else []


def find_prefix_file(prefix, pattern, missing=None):
    """Find a built file under the prefix, preferring installed copies.

    Glob results sort build-tree paths last so an installed library wins
    over an intermediate object of the same name.  When nothing matches,
    return the missing fallback when one is given (dry-run placeholders)
    and exit otherwise.
    """
    matches = sorted(glob.glob(os.path.join(prefix, "**", pattern),
                                recursive=True),
                     key=lambda path: ("build" in path.split(os.sep), path))
    if not matches:
        if missing is not None:
            return missing
        sys.exit("error: %s not found under %s" % (pattern, prefix))
    return matches[0]


def header_dir(prefix, header, dry_run=False):
    """Directory containing a built header under the prefix."""
    if dry_run:
        found = find_prefix_file(prefix, header,
                                 missing=os.path.join(prefix, "include",
                                                      header))
        return os.path.dirname(found)
    return os.path.dirname(find_prefix_file(prefix, header))


def stage_runtime_windows(prefix, out, dry_run=False):
    """Copy prefix DLLs beside the exe and SoapySDR modules into modules/.

    Modules that are no longer selected are pruned so a deselected module
    cannot linger and load on the next launch.
    """
    if dry_run:
        log("+ stage runtime DLLs and modules to %s" % out)
        return
    os.makedirs(out, exist_ok=True)
    for dll in glob.glob(os.path.join(prefix, "bin", "*.dll")):
        shutil.copy(dll, out)
    for mods in glob.glob(os.path.join(prefix, "lib", "SoapySDR", "modules*")):
        dest = os.path.join(out, "modules")
        os.makedirs(dest, exist_ok=True)
        wanted = set()
        for dll in glob.glob(os.path.join(mods, "*.dll")):
            wanted.add(os.path.basename(dll))
            shutil.copy(dll, dest)
        for stale in glob.glob(os.path.join(dest, "*.dll")):
            if os.path.basename(stale) not in wanted:
                log("removing deselected module %s" % stale)
                if not dry_run:
                    os.remove(stale)
    log("staged runtime to %s" % out)


def stage_dlls(libs, prefix, dry_run=False):
    """Copy each library's sibling DLLs into the prefix bin directory.

    Skips C runtime DLLs: stale copies beside the exe shadow the system
    runtime and crash builds from a newer toolchain.
    """
    dest = os.path.join(prefix, "bin")
    if dry_run:
        log("+ stage dependency DLLs to %s" % dest)
        return
    os.makedirs(dest, exist_ok=True)
    for lib in libs:
        for dll in glob.glob(os.path.join(os.path.dirname(lib), "*.dll")):
            base = os.path.basename(dll).lower()
            if base.startswith(("msvcp", "msvcr", "vcruntime", "concrt", "vcomp")):
                continue
            target = os.path.join(dest, os.path.basename(dll))
            if os.path.abspath(dll) != os.path.abspath(target):
                shutil.copy(dll, target)


def soapy_module(name, url, prefix, config, jobs, arch, dry_run=False,
                 extra=None, env=None):
    """Clone, build, and install one SoapySDR module into the prefix.

    On Linux the installed module gets an $ORIGIN-relative rpath so it
    finds libSoapySDR and the device libraries two dirs up (usr/lib),
    which holds both for the prefix layout (lib/SoapySDR/modules*/) and
    the AppDir layout (bin/modules/). On macOS the module gets an
    absolute-prefix rpath so @rpath ids resolve both unbundled and at
    fixup_bundle time. The macOS stamp key covers the target arch so a
    cross build rebuilds modules first configured natively.
    """
    stamp = "mod-" + name.lower()
    flags = ["-DCMAKE_PREFIX_PATH=%s" % prefix] + (extra or [])
    if platform.system() == "Linux" and arch is None:
        # Plain -D passes $ORIGIN through verbatim (no shell involved).
        flags += ["-DCMAKE_INSTALL_RPATH=$ORIGIN/../../lib",
                  "-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON"]
    if platform.system() == "Darwin":
        flags += ["-DCMAKE_INSTALL_RPATH=%s" % os.path.join(prefix, "lib"),
                  "-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON"]
        target = (env or {}).get("CMAKE_OSX_ARCHITECTURES", "")
        floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET", "")
        key = stamp_key(flags + ([target] if target else [])
                        + ([floor] if floor else []))
    else:
        key = stamp_key(extra or [])
    floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET")
    if stamp_valid(prefix, stamp, key,
                   adopt=not dry_run and floor is None):
        log("%s already built; skipping" % name)
        return
    if os.path.exists(stamp_path(prefix, stamp)):
        log("%s flags changed; rebuilding" % name)
    src = os.path.join(prefix, "src", name)
    git_clone(url, src, dry_run)
    cmake_build(src, os.path.join(prefix, "build", name), config, jobs,
                prefix, arch, flags, dry_run, env)
    mark_done(prefix, stamp, dry_run, key)


def stamp_path(prefix, name):
    """Stamp file recording that a named build step completed."""
    return os.path.join(prefix, "stamps", name + ".done")


def stamp_key(parts):
    """Short hash of configure inputs; a flag edit must invalidate the stamp."""
    return hashlib.md5(repr(parts).encode()).hexdigest()[:12]


def stamp_valid(prefix, name, key=None, adopt=True):
    """True when a step can be skipped: stamp exists and, if keyed, matches.

    Pre-keying "ok" stamps are adopted once by writing the current key, so
    existing checkouts keep skipping until flags actually change.
    """
    path = stamp_path(prefix, name)
    if not os.path.exists(path):
        return False
    if key is None:
        return True
    with open(path) as handle:
        seen = handle.read().strip()
    if seen == key:
        return True
    if seen == "ok" and adopt:
        with open(path, "w") as handle:
            handle.write("%s\n" % key)
        return True
    return False


def mark_done(prefix, name, dry_run=False, key=None):
    """Record a completed step; never writes anything during a dry run."""
    if dry_run:
        return
    os.makedirs(os.path.dirname(stamp_path(prefix, name)), exist_ok=True)
    with open(stamp_path(prefix, name), "w") as handle:
        handle.write("%s\n" % (key or "ok"))


def configure_stamp_path(build_dir):
    return os.path.join(build_dir, "cmake-configure.done")


def configure_up_to_date(build_dir, cmd, env=None):
    """True when a cmake configure can be skipped: cache exists, flags match.

    The native build still re-runs configure itself when CMakeLists
    changes, so skipping here only avoids redundant FetchContent checks.
    """
    if not os.path.exists(os.path.join(build_dir, "CMakeCache.txt")):
        return False
    stamp = configure_stamp_path(build_dir)
    if not os.path.exists(stamp):
        return False
    with open(stamp) as handle:
        seen = handle.read().strip()
    parts = list(cmd)
    if env:
        parts += sorted(env.items())
    return seen == stamp_key(parts)


def run_configure(build_dir, cmd, dry_run=False, env=None):
    """Run a cmake configure unless an identical one already succeeded."""
    parts = list(cmd)
    if env:
        parts += sorted(env.items())
    if configure_up_to_date(build_dir, cmd, env):
        log("cmake configure unchanged; skipping")
        return
    run(cmd, dry_run=dry_run, env=env)
    if not dry_run:
        with open(configure_stamp_path(build_dir), "w") as handle:
            handle.write("%s\n" % stamp_key(parts))


def macos_stamp_parts(env, host=None):
    """Stamp inputs distinguishing macOS build flavors; None off-mac.

    Covers the target architecture, the autoconf host triplet, and the
    deployment-target floor, so a restored cache from another flavor
    (or predating the floor pin) rebuilds instead of silently reusing
    binaries that will not load where the bundle targets.
    """
    env = env or {}
    if "CMAKE_OSX_ARCHITECTURES" not in env:
        return None
    return [env.get("CMAKE_OSX_ARCHITECTURES"), host,
            env.get("MACOSX_DEPLOYMENT_TARGET")]


def ensure_macos_prefix_flavor(prefix, arch, host, min_version, skip_deps,
                               dry_run=False):
    """Wipe a macOS prefix built for another flavor, or fail when reusing it.

    A restored cache (or local prefix) from another architecture or
    deployment floor rebuilds nothing on its own: stamps match, build
    trees look fresh, and the bundle ships stale binaries. A recorded
    flavor mismatch therefore rebuilds from scratch; unknown provenance
    wipes only when a floor is demanded, otherwise it is adopted.
    --skip-deps never wipes: reusing a mismatched prefix fails loudly
    instead. Use --deps-prefix for side-by-side flavors.
    """
    flavor = "%s|%s|%s" % (arch, host, min_version)
    path = os.path.join(prefix, "macos-flavor")
    if dry_run:
        log("+ ensure macOS prefix flavor %s" % flavor)
        return
    try:
        with open(path) as handle:
            recorded = handle.read().strip()
    except OSError:
        recorded = None
    if recorded == flavor:
        return
    if skip_deps:
        if recorded is None:
            return
        sys.exit("error: dependency prefix %s holds macOS flavor %s; "
                 "rebuild without --skip-deps or pass --clean"
                 % (prefix, recorded))
    if recorded is None and min_version is None:
        os.makedirs(prefix, exist_ok=True)
        with open(path, "w") as handle:
            handle.write("%s\n" % flavor)
        return
    if recorded is None:
        log("dependency prefix flavor unknown; rebuilding from scratch "
            "for macOS %s (use --deps-prefix for side-by-side flavors)"
            % flavor)
    else:
        log("dependency prefix flavor changed (%s -> %s); rebuilding from "
            "scratch (use --deps-prefix for side-by-side flavors)"
            % (recorded, flavor))
    if os.path.isdir(prefix):
        _rmtree(prefix)
    os.makedirs(prefix, exist_ok=True)
    with open(path, "w") as handle:
        handle.write("%s\n" % flavor)


def parse_args(argv):
    parser = argparse.ArgumentParser(description="Build CubicSDR from this checkout.")
    parser.add_argument("--platform", default="auto",
                        choices=["auto", "windows", "linux", "macos"])
    parser.add_argument("--config", default="Release", choices=["Release", "Debug"])
    parser.add_argument("--arch", default="x64", choices=["x64", "Win32"])
    parser.add_argument("--vs-version", type=int, default=18, choices=[17, 18],
                        help="Visual Studio major version for Windows builds "
                        "(17 = 2022, 18 = 2026)")
    parser.add_argument("--macos-arch", default="native",
                        choices=["native", "x86_64", "arm64"],
                        help="macOS binary architecture; anything but native "
                        "cross-compiles via -arch flags")
    parser.add_argument("--macos-min-version", default=None,
                        help="macOS deployment target (e.g. 11.0); pins "
                        "MACOSX_DEPLOYMENT_TARGET and -mmacosx-version-min "
                        "for the app and every dependency so the bundle "
                        "still loads on older macOS releases")
    parser.add_argument("--jobs", default=str(min(os.cpu_count() or 2, 8)),
                        help="parallel build jobs (default: CPU count, max 8)")
    parser.add_argument("--deps-prefix", default=None)
    parser.add_argument("--skip-deps", action="store_true")
    parser.add_argument("--modules", default="default",
                        help="'default', 'all', 'none', or comma-separated module list")
    parser.add_argument("--skip-app", action="store_true",
                        help="build and stage modules only; skip the CubicSDR app")
    parser.add_argument("--spike", default=None,
                        help="build only the named experiment under spike/ "
                        "(e.g. tuner) instead of the app")
    parser.add_argument("--shaders", default="prebuilt", choices=["prebuilt", "build"],
                        help="use committed shader headers or rebuild them "
                        "with shaderc (spike builds)")
    parser.add_argument("--build-deps", action="store_true",
                        help="build liquid-dsp, SoapySDR, and the SDR module "
                        "libraries from source instead of using system packages "
                        "(Linux); hamlib and the other dev packages still come "
                        "from the system")
    parser.add_argument("--digital-lab", action="store_true",
                        help="enable the experimental digital-lab modems and console")
    parser.add_argument("--run-tests", action="store_true",
                        help="configure, build, and run the C++ unit tests "
                        "after the platform build")
    parser.add_argument("--package", default="none",
                        choices=["none", "deb", "nsis", "dmg", "appimage"])
    parser.add_argument("--clean", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    return parser.parse_args(argv)


def default_prefix():
    """Dependency prefix; overridable with --deps-prefix."""
    return os.path.join(ROOT, "build", "deps")


def _rmtree(path):
    """Remove a directory tree, retrying read-only files (git objects)."""
    def _onerror(func, target, _exc):
        os.chmod(target, 0o700)
        func(target)
    shutil.rmtree(path, onerror=_onerror)


def _checkout_matches(dest, branch):
    """True when dest's checkout is already at the requested branch or tag."""
    try:
        wanted = subprocess.run(
            ["git", "-C", dest, "rev-parse", "--verify", "--quiet",
             "%s^{commit}" % branch],
            capture_output=True, text=True, check=False)
        head = subprocess.run(["git", "-C", dest, "rev-parse", "HEAD"],
                              capture_output=True, text=True, check=False)
    except OSError:
        return False
    return (wanted.returncode == 0 and head.returncode == 0
            and wanted.stdout.strip() == head.stdout.strip())


def git_clone(url, dest, dry_run=False, branch=None):
    """Shallow-clone url once; reuse the existing checkout on later runs.

    When a branch (or tag) is pinned but the existing checkout predates the
    pin, it is removed and re-cloned so stale sources can never silently
    satisfy a new pin.
    """
    if os.path.isdir(dest):
        if branch and not dry_run and not _checkout_matches(dest, branch):
            log("%s predates branch %s; re-cloning" % (dest, branch))
            _rmtree(dest)
        else:
            log("%s exists; reusing" % dest)
            return
    cmd = ["git", "clone", "--depth", "1"]
    if branch:
        cmd += ["-b", branch]
    run(cmd + [url, dest], dry_run=dry_run)


def normalize_liquid_macos(prefix, dry_run=False):
    """Make the macOS liquid-dsp install link statically.

    liquid-dsp ignores --disable-shared: it always installs its shared
    library, and on Darwin the static archive is named libliquid.ar,
    which FindLiquid never looks for. Rename the archive to libliquid.a
    and drop the shared library so the app links (and bundles nothing
    of) the static archive; a bare-install-name dylib breaks
    fixup_bundle at packaging time.
    """
    pairs = [(os.path.join(prefix, "lib", "libliquid.ar"),
              os.path.join(prefix, "lib", "libliquid.a"))]
    if dry_run:
        log("+ normalize macOS liquid-dsp install to static-only")
        return
    for src, dest in pairs:
        if os.path.isfile(src):
            log("renaming %s to %s; macOS links liquid-dsp statically"
                % (os.path.basename(src), os.path.basename(dest)))
            os.replace(src, dest)
    for stale in glob.glob(os.path.join(prefix, "lib", "libliquid*.dylib")):
        log("removing shared %s; macOS links liquid-dsp statically"
            % os.path.basename(stale))
        os.remove(stale)


def normalize_liquid_linux(prefix, dry_run=False):
    """Drop any shared liquid-dsp install; Linux links it statically.

    liquid-dsp ignores --disable-shared: it always installs
    libliquid.so alongside the archive, and FindLiquid prefers the
    shared object. A shared liquid becomes an unshippable runtime
    dependency for packaged builds, so remove it after install.
    """
    if dry_run:
        log("+ normalize Linux liquid-dsp install to static-only")
        return
    for stale in glob.glob(os.path.join(prefix, "lib", "libliquid.so*")):
        log("removing shared %s; Linux links liquid-dsp statically"
            % os.path.basename(stale))
        os.remove(stale)


def build_liquid(prefix, jobs, dry_run=False, env=None, host=None):
    """Autotools-build liquid-dsp into the prefix (no distro package exists).

    Static only: nothing dlopens liquid-dsp, so a shared library would
    just be another runtime dependency for packaged builds to carry.
    """
    flags = ["--disable-shared", "--enable-static"] + LIQUID_PORTABLE_FLAGS
    stamp = "lib-liquid"
    parts = macos_stamp_parts(env, host)
    key = stamp_key([LIQUID_TAG] + flags + (parts or []))
    floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET")
    if not dry_run:
        for stale in glob.glob(os.path.join(prefix, "lib", "libliquid.so*")):
            log("removing stale shared %s" % stale)
            os.remove(stale)
        if (not glob.glob(os.path.join(prefix, "lib", "libliquid.a"))
                and os.path.exists(stamp_path(prefix, stamp))):
            os.remove(stamp_path(prefix, stamp))
        if os.path.exists(stamp_path(prefix, "liquid")):
            os.remove(stamp_path(prefix, "liquid"))
    if stamp_valid(prefix, stamp, key,
                   adopt=not dry_run and floor is None):
        log("liquid-dsp already built; skipping")
        return
    if os.path.exists(stamp_path(prefix, stamp)):
        log("liquid-dsp flags changed; rebuilding")
    src = os.path.join(prefix, "src", "liquid-dsp")
    git_clone(LIQUID_URL, src, dry_run, branch=LIQUID_TAG)
    cmd = ["./configure", "--prefix=%s" % prefix] + flags
    if host is not None:
        cmd += ["--host=%s" % host]
    run(["sh", "bootstrap.sh"], cwd=src, dry_run=dry_run, env=env)
    run(cmd, cwd=src, dry_run=dry_run, env=env)
    run(["make", "-j%s" % jobs], cwd=src, dry_run=dry_run, env=env)
    run(["make", "install"], cwd=src, dry_run=dry_run, env=env)
    mark_done(prefix, stamp, dry_run, key)


def clang_builtins_lib(llvm_dir, arch):
    """Clang runtime builtins archive that liquid-dsp objects link against.

    Clang lowers _Complex multiply to __mulsc3 calls that only its own
    runtime provides; MSVC link has no equivalent, so the app link needs
    this archive explicitly. The VS layout nests x64 under x64/ but keeps
    x86 directly under lib/; newest LLVM release wins.
    """
    if arch == "x64":
        parts = ["x64", "lib", "clang", "*", "lib", "windows",
                 "clang_rt.builtins-x86_64.lib"]
    else:
        parts = ["lib", "clang", "*", "lib", "windows",
                 "clang_rt.builtins-i386.lib"]
    matches = sorted(glob.glob(os.path.join(llvm_dir, *parts)))
    if matches:
        return os.path.normpath(matches[-1])
    sys.exit("error: %s not found under %s; repair the VS Clang install"
             % (parts[-1], llvm_dir))


def build_liquid_windows(prefix, config, arch, jobs, dry_run=False):
    """Build liquid-dsp from source with the VS-bundled clang-cl.

    MSVC cl cannot compile liquid-dsp (no C99 _Complex), so the Windows
    build uses the VS-bundled clang-cl at the pinned tag with a
    repo-owned complex.h shim plus a small patch set (timers, cpuid,
    bit ops) under cmake/liquid-clangcl. Static only, matching the
    other platforms.

    Both x64 and Win32 build; x86 cross-compiles from the x64 clang
    with --target and links the i386 runtime builtins. Ninja is ensured
    before the developer shell is captured so the capture inherits its
    PATH entry.
    """
    support = os.path.join(ROOT, "cmake", "liquid-clangcl")
    shim = os.path.join(support, "shim")
    patches = sorted(glob.glob(os.path.join(support, "patches", "*.patch")))
    if not patches and not dry_run:
        sys.exit("error: no liquid-dsp patches under %s" % support)
    cflags = ["/I\"%s\"" % shim.replace(os.sep, "/"),
              "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS"]
    cxxflags = []
    ldflags = []
    if arch != "x64":
        cflags = ["--target=i686-pc-windows-msvc"] + cflags
        cxxflags = ["--target=i686-pc-windows-msvc"]
        ldflags = ["-DCMAKE_EXE_LINKER_FLAGS=/machine:X86"]
    try:
        llvm = vs_llvm_dir()
    except SystemExit:
        if not dry_run:
            raise
        llvm = "Llvm"
    clang = os.path.join(llvm, "x64", "bin", "clang-cl.exe")
    opts = ["-DBUILD_SHARED_LIBS=OFF", "-DBUILD_STATIC_LIBS=ON",
            "-DBUILD_AUTOTESTS=OFF", "-DBUILD_BENCHMARKS=OFF",
            "-DBUILD_EXAMPLES=OFF", "-DBUILD_SANDBOX=OFF",
            "-DFIND_SIMD=OFF", "-DFIND_FFTW=OFF", "-DFIND_THREADS=OFF",
            "-DC_SSE_FOUND=1", "-DC_SSE2_FOUND=1", "-DC_SSE3_FOUND=1",
            "-DC_SSSE3_FOUND=1", "-DC_SSE41_FOUND=1", "-DC_SSE42_FOUND=1",
            "-DENABLE_TIMESTAMPS=OFF"]
    stamp = "lib-liquid"
    parts = [LIQUID_TAG, arch, config, clang] + cflags + cxxflags + ldflags + opts
    for path in patches + [os.path.join(shim, "complex.h")]:
        with open(path, "rb") as handle:
            parts.append(handle.read())
    key = stamp_key(parts)
    if stamp_valid(prefix, stamp, key):
        log("liquid-dsp already built; skipping")
        return
    if os.path.exists(stamp_path(prefix, stamp)):
        log("liquid-dsp flags changed; rebuilding")
    ensure_ninja(dry_run)
    ninja = shutil.which("ninja") or "ninja"
    src = os.path.join(prefix, "src", "liquid-dsp")
    git_clone(LIQUID_URL, src, dry_run, branch=LIQUID_TAG)
    run(["git", "-C", src, "checkout", "--", "."], dry_run=dry_run)
    run(["git", "-C", src, "apply"] + patches, dry_run=dry_run)
    build = os.path.join(src, "cmake-build")
    if os.path.exists(build) and not dry_run:
        _rmtree(build)
    env = vsdevcmd_env(arch, dry_run)
    cmd = ["cmake", "-S", src, "-B", build, "-G", "Ninja",
           "-DCMAKE_MAKE_PROGRAM=%s" % ninja.replace(os.sep, "/"),
           "-DCMAKE_C_COMPILER=%s" % clang.replace(os.sep, "/"),
           "-DCMAKE_CXX_COMPILER=%s" % clang.replace(os.sep, "/"),
           "-DCMAKE_BUILD_TYPE=%s" % config,
           "-DCMAKE_C_FLAGS=%s" % " ".join(cflags)]
    if cxxflags:
        cmd += ["-DCMAKE_CXX_FLAGS=%s" % " ".join(cxxflags)]
    run(cmd + ldflags + opts, dry_run=dry_run, env=env)
    run(["cmake", "--build", build, "--parallel", str(jobs)],
        dry_run=dry_run, env=env)
    run(["cmake", "--install", build, "--prefix", prefix], dry_run=dry_run)
    if not dry_run:
        dest = os.path.join(prefix, "lib")
        os.makedirs(dest, exist_ok=True)
        shutil.copy(clang_builtins_lib(llvm, arch),
                    os.path.join(dest, "clang_rt.builtins.lib"))
    mark_done(prefix, stamp, dry_run, key)


def build_libwsjtx(prefix, config, jobs, arch=None, dry_run=False,
                   env=None):
    """Build libwsjtx (K1JT weak-signal decoders) into the prefix.

    Shared: the word tables are too large to bake into the app
    binary, so the app links the import library and each platform
    bundles the runtime (prefix bin glob on Windows, fixup_bundle
    closure on macOS, prefix .so glob plus linuxdeploy on AppImage,
    explicit private-lib install on DEB). Tests stay off; libwsjtx
    verifies itself in its own CI.
    """
    build_clib_windows(
        "libwsjtx", WSJTX_URL, prefix, config, arch, jobs,
        ["-DCMAKE_PREFIX_PATH=%s" % prefix,
         "-DCMAKE_INSTALL_LIBDIR=lib",
         "-DBUILD_SHARED_LIBS=ON",
         "-DWSJTX_BUILD_TESTS=OFF"],
        branch=WSJTX_TAG, dry_run=dry_run, env=env)


def soapy_build_dir(prefix):
    """Out-of-source build directory for SoapySDR itself."""
    return os.path.join(prefix, "src", "SoapySDR", "build")


def soapy_install_complete(prefix):
    """True when the SoapySDR install has a usable dev link and versioned library.

    The stamp only records that an install once ran; a cached prefix can
    lose the versioned dylib while keeping the dev link, which still links
    but breaks fixup_bundle's @rpath resolution at packaging time.
    """
    libdir = os.path.join(prefix, "lib")
    if not os.path.exists(os.path.join(libdir, "libSoapySDR.dylib")):
        return False
    versioned = [path for path in
                 glob.glob(os.path.join(libdir, "libSoapySDR.*.dylib"))
                 if os.path.exists(path)]
    return len(versioned) > 0


def build_soapy(prefix, config, jobs, arch=None, dry_run=False, env=None,
                host=None):
    """Build pinned SoapySDR into the prefix; MSVC when arch is given."""
    src = os.path.join(prefix, "src", "SoapySDR")
    parts = macos_stamp_parts(env, host)
    key = stamp_key(parts) if parts is not None else None
    floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET")
    if stamp_valid(prefix, "soapy", key,
                   adopt=not dry_run and floor is None):
        if dry_run or platform.system() != "Darwin" or soapy_install_complete(prefix):
            log("SoapySDR already built; skipping")
            return
        log("SoapySDR install incomplete; rebuilding")
        os.remove(stamp_path(prefix, "soapy"))
    elif key is not None and os.path.exists(stamp_path(prefix, "soapy")):
        log("SoapySDR flags changed; rebuilding")
    git_clone(SOAPY_URL, src, dry_run, branch=SOAPY_TAG)
    cmd = ["cmake", "-S", src, "-B", soapy_build_dir(prefix),
           "-DCMAKE_BUILD_TYPE=%s" % config,
           "-DCMAKE_INSTALL_PREFIX=%s" % prefix]
    if arch:
        cmd += ["-G", vs_generator(), "-A", arch]
    run(cmd, dry_run=dry_run, env=env)
    if arch:
        run(["cmake", "--build", soapy_build_dir(prefix), "--config", config,
             "--parallel", str(jobs)], dry_run=dry_run, env=env)
        run(["cmake", "--install", soapy_build_dir(prefix), "--config", config],
            dry_run=dry_run, env=env)
    else:
        run(["cmake", "--build", soapy_build_dir(prefix), "-j", str(jobs)],
            dry_run=dry_run, env=env)
        run(["cmake", "--install", soapy_build_dir(prefix)], dry_run=dry_run,
            env=env)
    mark_done(prefix, "soapy", dry_run, key)


def find_soapysdr_cmake(prefix, dry_run=False):
    """Locate the installed SoapySDRConfig.cmake for the macOS preset."""
    matches = glob.glob(os.path.join(prefix, "**", "SoapySDRConfig.cmake"), recursive=True)
    if matches:
        return os.path.dirname(matches[0])
    if dry_run:
        return os.path.join(prefix, "lib", "cmake", "SoapySDR")
    sys.exit("error: SoapySDRConfig.cmake not found under %s" % prefix)


def fetch_hamlib_windows(prefix, arch, dry_run=False):
    """Unpack the Hamlib Windows archive and build its MSVC import library."""
    if stamp_valid(prefix, "hamlib", key=HAMLIB_VERSION, adopt=False):
        log("hamlib already fetched; skipping")
    else:
        tag = "w64" if arch == "x64" else "w32"
        dest = os.path.join(prefix, "src", "hamlib-%s-%s" % (tag, HAMLIB_VERSION))
        if not os.path.isdir(dest):
            download(HAMLIB_URL % tag, dest + ".zip", dry_run)
            if not dry_run:
                with zipfile.ZipFile(dest + ".zip") as archive:
                    archive.extractall(os.path.join(prefix, "src"))
        machine = "X64" if arch == "x64" else "X86"
        run([msvc_lib_exe() if not dry_run else "lib",
             "/def:libhamlib-4.def", "/MACHINE:%s" % machine],
            cwd=os.path.join(dest, "lib", "msvc"), dry_run=dry_run)
        mark_done(prefix, "hamlib", dry_run, key=HAMLIB_VERSION)
    base = os.path.join(prefix, "src", "hamlib-%s-%s" % ("w64" if arch == "x64" else "w32", HAMLIB_VERSION))
    return os.path.join(base, "lib", "msvc", "libhamlib-4.lib"), os.path.join(base, "include")


def ensure_nsis(dry_run=False):
    """Make makensis available, falling back to the default install location.

    The NSIS installer does not add itself to PATH, so check the standard
    Program Files locations before reporting the tool missing.
    """
    if shutil.which("makensis") is not None:
        return
    for base in (os.environ.get("ProgramFiles(x86)", ""),
                 os.environ.get("ProgramFiles", "")):
        candidate = os.path.join(base, "NSIS")
        if os.path.isfile(os.path.join(candidate, "makensis.exe")):
            log("+ using NSIS at %s" % candidate)
            if not dry_run:
                os.environ["PATH"] = candidate + os.pathsep + os.environ.get("PATH", "")
            return
    if dry_run:
        log("would require tool 'makensis'")
    else:
        sys.exit("error: required tool 'makensis' not found on PATH")


def ensure_ninja(dry_run=False):
    """Make ninja available, falling back to the Visual Studio copy.

    The CMake workload ships ninja without adding it to PATH, so check
    the Visual Studio install before reporting the tool missing.
    """
    if shutil.which("ninja") is not None:
        return
    if not dry_run:
        candidate = os.path.join(vs_install_root("ninja"),
                                 "Common7", "IDE", "CommonExtensions",
                                 "Microsoft", "CMake", "Ninja")
        if os.path.isfile(os.path.join(candidate, "ninja.exe")):
            log("+ using ninja at %s" % candidate)
            os.environ["PATH"] = candidate + os.pathsep + os.environ.get("PATH", "")
            return
    if dry_run:
        log("would require tool 'ninja'")
    else:
        sys.exit("error: required tool 'ninja' not found; install the VS "
                 "CMake workload or choco install ninja")


def fetch_vc_redist(prefix, arch, dry_run=False):
    """Download the matching VC++ redistributable for the NSIS installer."""
    name = "vc_redist.%s.exe" % arch
    dest = os.path.join(prefix, "vc_redist.%s.vs%d.exe" % (arch, VS_VERSION))
    if not os.path.exists(dest):
        download("https://aka.ms/vs/%d/release/%s" % (VS_VERSION, name),
                 dest, dry_run)
    return dest


PTHREADS_VERSION = "3.0.3.1"
PTHREADS_URL = "https://github.com/GerHobbelt/pthread-win32/archive/refs/tags/v%s.zip"
FFTW_VERSION = "3.3.5"
LIBUSB_VERSION = "1.0.27"


def build_libusb_windows(prefix, config, arch, dry_run=False):
    """Build libusb from its vendored MSVC solution; return headers and lib."""
    if os.path.exists(stamp_path(prefix, "libusb")):
        log("libusb already built; skipping")
    else:
        src = os.path.join(prefix, "src", "libusb")
        git_clone("https://github.com/libusb/libusb", src, dry_run)
        msbuild_sln(os.path.join(src, "msvc", "libusb.sln"), config, arch,
                    dry_run)
        mark_done(prefix, "libusb", dry_run)
    src = os.path.join(prefix, "src", "libusb")
    lib = find_prefix_file(os.path.join(src, "build"), "libusb-1.0.lib",
                           missing=(os.path.join(src, "build",
                                                 "libusb-1.0.lib")
                                    if dry_run else None))
    return os.path.join(src, "libusb"), lib


def build_pthreads_windows(prefix, config, arch, dry_run=False):
    """Build pthread-win32 and generate a PThreads4W config shim for CMake.

    Upstream find modules expect PThreads4W target names that the old
    pthread-win32 package does not ship, hence the generated shim.
    """
    dest = os.path.join(prefix, "src", "pthread-win32-%s" % PTHREADS_VERSION)
    if os.path.exists(stamp_path(prefix, "pthreads")):
        log("pthreads already built; skipping")
    else:
        download(PTHREADS_URL % PTHREADS_VERSION, dest + ".zip", dry_run)
        if not dry_run:
            unzip_staged(dest + ".zip", dest, dry_run)
        msbuild_sln(os.path.join(dest, "windows", "VS2019", "pthread.2019.sln"),
                    config, arch, dry_run, upgrade=True)
        mark_done(prefix, "pthreads", dry_run)
    bit = "64bit-x64" if arch == "x64" else "32bit-x86"
    lib = os.path.join(dest, "windows", "VS2019", "bin",
                       "%s-Unicode-%s" % (config, bit), "pthread.lib")
    config_file = os.path.join(prefix, "cmake", "PThreads4WConfig.cmake")
    if not dry_run:
        os.makedirs(os.path.dirname(config_file), exist_ok=True)
        with open(config_file, "w") as handle:
            handle.write("if(NOT TARGET PThreads4W::PThreads4W)\n"
                         "  add_library(PThreads4W::PThreads4W UNKNOWN IMPORTED)\n"
                         "  set_target_properties(PThreads4W::PThreads4W PROPERTIES\n"
                         "    IMPORTED_LOCATION \"%s\"\n"
                         "    INTERFACE_INCLUDE_DIRECTORIES \"%s\")\n"
                         "endif()\n" % (lib.replace("\\", "/"), dest.replace("\\", "/")))
    return dest, lib


def stage_libusb_windows(prefix, arch, dry_run=False):
    """Lay out libusb headers and binaries in the shape finders expect."""
    usb_src = os.path.join(prefix, "src", "libusb")
    dest = os.path.join(prefix, "libusb")
    if os.path.exists(stamp_path(prefix, "libusb-stage")):
        log("libusb already staged; skipping")
    else:
        if not dry_run:
            inc = os.path.join(dest, "include", "libusb-1.0")
            os.makedirs(inc, exist_ok=True)
            shutil.copy(os.path.join(usb_src, "libusb", "libusb.h"), inc)
            sub = "MS64" if arch == "x64" else "MS32"
            libdir = os.path.join(dest, sub, "dll")
            os.makedirs(libdir, exist_ok=True)
            for pattern in ("libusb-1.0.lib", "libusb-1.0.dll"):
                for found in glob.glob(os.path.join(usb_src, "build", "**", pattern),
                                       recursive=True):
                    shutil.copy(found, libdir)
                    break
        mark_done(prefix, "libusb-stage", dry_run)
    return dest


def install_boost_windows(prefix, arch, dry_run=False):
    """Run the prebuilt Boost installer into the prefix (UHD needs it).

    Boost binary installers are per-MSVC-version, so BOOST_MSVC must match
    the compiler; see boost_lib_dir for locating the matching lib dir.
    """
    dest = os.path.join(prefix, "boost")
    if os.path.exists(stamp_path(prefix, "boost")):
        log("boost already installed; skipping")
    else:
        bit = "64" if arch == "x64" else "32"
        installer = os.path.join(
            prefix, "src",
            "boost_%s-msvc-%s-%s.exe"
            % (BOOST_VERSION.replace(".", "_"), BOOST_MSVC, bit))
        download("https://downloads.sourceforge.net/project/boost/boost-binaries/"
                 "%s/boost_%s-msvc-%s-%s.exe"
                 % (BOOST_VERSION, BOOST_VERSION.replace(".", "_"),
                    BOOST_MSVC, bit),
                 installer, dry_run)
        run([installer, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
             "/DIR=%s" % dest], dry_run=dry_run)
        mark_done(prefix, "boost", dry_run)
    return dest


def find_sdrplay_api(arch, dry_run=False):
    """Locate a local vendor SDRplay API 3.x install, or None when absent.

    The registry key its installer writes is honored, with the default
    install path as fallback. Both the header and the arch-matching DLL
    must exist for the install to count. Local installs win over the
    prefix fetch so developer machines skip the 50MB download.
    """
    default = os.path.join("C:\\", "Program Files", "SDRplay", "API")
    if dry_run:
        return default
    api_dir = default
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            "SOFTWARE\\SDRplay\\Service\\API") as key:
            api_dir, _ = winreg.QueryValueEx(key, "Install_Dir")
    except OSError:
        pass
    subdir = "x64" if arch == "x64" else "x86"
    if (os.path.isfile(os.path.join(api_dir, "inc", "sdrplay_api.h"))
            and os.path.isfile(os.path.join(api_dir, subdir, "sdrplay_api.dll"))):
        return api_dir
    return None


def fetch_sdrplay_api_windows(prefix, arch, dry_run=False):
    """Unpack the vendor SDRplay API installer into the prefix.

    Downloads the API installer plus innoextract (one-time; the stamp
    and download()'s skip-if-exists make reruns free) and extracts
    without admin rights, so CI machines need no SDRplay install.
    Returns (include dir, import lib, runtime DLL) for the target arch.
    """
    tag = "sdrplay-api-%s" % arch
    dest = os.path.join(prefix, "src",
                        "sdrplay-api-%s" % SDRPLAY_API_VERSION)
    installer = os.path.join(
        prefix, "src",
        "SDRplayAPI-Windows-%s.exe" % SDRPLAY_API_VERSION)
    if stamp_valid(prefix, tag, SDRPLAY_API_VERSION, adopt=False):
        log("sdrplay api already fetched; skipping")
    else:
        download(SDRPLAY_API_URLS["windows"], installer, dry_run)
        inno_dir = os.path.join(prefix, "src", "innoextract")
        inno_exe = os.path.join(inno_dir, "innoextract.exe")
        if not dry_run and not os.path.isfile(inno_exe):
            download(INNOEXTRACT_URL, inno_dir + ".zip", dry_run)
            with zipfile.ZipFile(inno_dir + ".zip") as archive:
                archive.extractall(inno_dir)
        log("+ extract SDRplay API with innoextract")
        run([inno_exe, "-e", "-d", dest, installer], dry_run=dry_run)
        mark_done(prefix, tag, dry_run, SDRPLAY_API_VERSION)
    api = os.path.join(dest, "app", "API")
    subdir = "x64" if arch == "x64" else "x86"
    return (os.path.join(api, "inc"),
            os.path.join(api, subdir, "sdrplay_api.lib"),
            os.path.join(api, subdir, "sdrplay_api.dll"))


def sdrplay_api_windows(prefix, arch, dry_run=False):
    """Headers/lib/DLL for the SDRplay API: local install when usable,
    else a prefix-local fetch. Returns (include dir, import lib, DLL)."""
    found = find_sdrplay_api(arch, dry_run)
    if found is not None:
        subdir = "x64" if arch == "x64" else "x86"
        return (os.path.join(found, "inc"),
                os.path.join(found, subdir, "sdrplay_api.lib"),
                os.path.join(found, subdir, "sdrplay_api.dll"))
    return fetch_sdrplay_api_windows(prefix, arch, dry_run)


def patch_uhd_windows(src, dry_run=False):
    """Provide struct timeval for UHD's USB transport on MSVC.

    Current libusb headers no longer define struct timeval on Windows, so
    winsock2.h (which does) is included first. Idempotent via the marker.
    """
    target = os.path.join(src, "host", "lib", "transport", "libusb1_base.cpp")
    marker = "#include <winsock2.h>  // CubicSDR build: struct timeval on MSVC"
    if dry_run:
        log("+ patch %s for MSVC timeval" % target)
        return
    with open(target, "r", newline="") as handle:
        text = handle.read()
    if marker not in text:
        log("patching %s for MSVC timeval" % target)
        text = text.replace('#include "libusb1_base.hpp"',
                            marker + '\n#include "libusb1_base.hpp"', 1)
        with open(target, "w", newline="") as handle:
            handle.write(text)


def boost_lib_dir(boost_root, arch, dry_run=False):
    """Resolve the Boost library dir, preferring the pinned MSVC version.

    The prebuilt layout is lib{32,64}-msvc-<ver>; fall back to the newest
    match so a newer installer keeps working, and to the constructed
    default when previewing or when nothing is installed yet.
    """
    tag = "64" if arch == "x64" else "32"
    if not dry_run:
        matches = sorted(glob.glob(
            os.path.join(boost_root, "lib%s-msvc-*" % tag)))
        for path in matches:
            if os.path.basename(path) == "lib%s-msvc-%s" % (tag, BOOST_MSVC):
                return path
        if matches:
            return matches[-1]
    return os.path.join(boost_root, "lib%s-msvc-%s" % (tag, BOOST_MSVC))


def patch_limesuite_rpath(src, dry_run=False):
    """Let our -D install rpath survive the LimeSuite build.

    LimeSuite unconditionally SETs CMAKE_INSTALL_RPATH to the install
    prefix lib dir, discarding the -D value soapy_module passes. Wrap it
    so an explicitly provided rpath (the $ORIGIN one) is honored, leaving
    default behavior untouched. Idempotent via the marker comment.
    """
    target = os.path.join(src, "CMakeLists.txt")
    marker = "# CubicSDR build: honor a pre-set install rpath"
    needle = 'SET(CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_PREFIX}/lib${LIB_SUFFIX}")'
    if dry_run:
        log("+ patch %s to honor pre-set install rpath" % target)
        return
    with open(target, "r", newline="") as handle:
        text = handle.read()
    if marker in text or needle not in text:
        return
    log("patching %s to honor pre-set install rpath" % target)
    text = text.replace(
        needle,
        marker + '\nif(NOT CMAKE_INSTALL_RPATH)\n' + needle +
        '\nendif()', 1)
    with open(target, "w", newline="") as handle:
        handle.write(text)


def ensure_mako(dry_run=False):
    """UHD code generation needs Python mako; install it when missing."""
    if dry_run:
        log("+ ensure python mako module")
        return
    check = subprocess.run([sys.executable, "-c", "import mako"],
                           capture_output=True)
    if check.returncode != 0:
        run([sys.executable, "-m", "pip", "install", "--user", "mako"],
            dry_run=dry_run)


def fetch_fftw_windows(prefix, arch, dry_run=False):
    """Fetch prebuilt FFTW and create its MSVC import library from the .def."""
    tag = "dll64" if arch == "x64" else "dll32"
    dest = os.path.join(prefix, "src", "fftw-%s-%s" % (FFTW_VERSION, tag))
    if os.path.exists(stamp_path(prefix, "fftw")):
        log("fftw already fetched; skipping")
    else:
        download("https://fftw.org/pub/fftw/fftw-%s-%s.zip" % (FFTW_VERSION, tag),
                 dest + ".zip", dry_run)
        if not dry_run:
            unzip_staged(dest + ".zip", dest, dry_run)
        machine = "X64" if arch == "x64" else "X86"
        run([msvc_lib_exe() if not dry_run else "lib", "/def:libfftw3f-3.def",
             "/MACHINE:%s" % machine], cwd=dest, dry_run=dry_run)
        mark_done(prefix, "fftw", dry_run)
    return dest, os.path.join(dest, "libfftw3f-3.lib")


def build_clib_windows(name, url, prefix, config, arch, jobs, extra,
                       subdir="", branch=None, dry_run=False, env=None):
    """Build one C library dependency; the stamp key covers flags and source.

    Reconfigures on every run (cheap) but recompiles only when the stamp
    is missing or the flags changed since the last build.
    """
    stamp = "lib-" + name
    key = stamp_key([extra or [], subdir, branch])
    if stamp_valid(prefix, stamp, key, adopt=not dry_run):
        log("%s already built; skipping" % name)
        return
    if os.path.exists(stamp_path(prefix, stamp)):
        log("%s flags changed; rebuilding" % name)
    src = os.path.join(prefix, "src", name)
    git_clone(url, src, dry_run, branch=branch)
    cmake_build(os.path.join(src, subdir) if subdir else src,
                os.path.join(prefix, "build", name), config, jobs, prefix,
                arch, extra, dry_run, env)
    mark_done(prefix, stamp, dry_run, key)


def build_modules_windows(prefix, config, arch, jobs, selected, dry_run=False):
    """Build the selected C libraries and SoapySDR modules for Windows.

    Shared C libraries (libusb, pthreads, FFTW, device libraries) are
    built first so each Soapy module can point at them; pure modules are
    handled by the repos/names tables at the end.
    """
    selected = [key for key in SUPPORTED_MODULES if key in set(selected)]
    sdrplay_inc = sdrplay_lib = sdrplay_dll = ""
    if "sdrplay" in selected:
        sdrplay_inc, sdrplay_lib, sdrplay_dll = sdrplay_api_windows(
            prefix, arch, dry_run)
    if not selected:
        return
    # Only pay for libusb/pthreads when a selected module links against them.
    need_usb = set(selected) & {"rtlsdr", "airspy", "airspyhf", "hackrf",
                               "limesuite", "bladerf", "pluto", "uhd"}
    usb_inc = usb_lib = pt_inc = pt_lib = ""
    if need_usb:
        usb_inc, usb_lib = build_libusb_windows(prefix, config, arch, dry_run)
        pt_inc, pt_lib = build_pthreads_windows(prefix, config, arch, dry_run)
        stage_dlls([usb_lib, pt_lib], prefix, dry_run)
    pthread_defs = ["-DTHREADS_PTHREADS_LIBRARY:PATH=%s" % pt_lib,
                    "-DTHREADS_PTHREADS_INCLUDE_DIR:PATH=%s" % pt_inc]
    pthread_win32_defs = \
        ["-DTHREADS_PTHREADS_WIN32_LIBRARY:PATH=%s" % pt_lib,
         "-DTHREADS_PTHREADS_INCLUDE_DIR:PATH=%s" % pt_inc]
    usb_defs = ["-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
                "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    usb_single_defs = ["-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
                       "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    if "hackrf" in selected:
        fftw_inc, fftw_lib = fetch_fftw_windows(prefix, arch, dry_run)
        stage_dlls([fftw_lib], prefix, dry_run)
        build_clib_windows(
            "hackrf", "https://github.com/greatscottgadgets/hackrf",
            prefix, config, arch, jobs,
            ["-DFFTW_LIBRARIES=%s" % fftw_lib,
             "-DFFTW_INCLUDES=%s" % fftw_inc,
             "-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            subdir="host", dry_run=dry_run)
    if "rtlsdr" in selected:
        build_clib_windows(
            "librtlsdr", "https://github.com/rtlsdrblog/rtl-sdr-blog",
            prefix, config, arch, jobs, pthread_defs + usb_defs,
            dry_run=dry_run)
    if "airspy" in selected:
        build_clib_windows(
            "airspyone_host", "https://github.com/airspy/airspyone_host",
            prefix, config, arch, jobs, pthread_win32_defs + usb_single_defs,
            dry_run=dry_run)
    if "airspyhf" in selected:
        build_clib_windows(
            "airspyhf", "https://github.com/airspy/airspyhf",
            prefix, config, arch, jobs, pthread_win32_defs + usb_single_defs,
            dry_run=dry_run)
    if "limesuite" in selected:
        build_clib_windows(
            "LimeSuite", "https://github.com/myriadrf/LimeSuite",
            prefix, config, arch, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARY:PATH=%s" % usb_lib],
            dry_run=dry_run)
    if "pluto" in selected:
        build_clib_windows(
            "zstd", "https://github.com/facebook/zstd",
            prefix, config, arch, jobs,
            ["-DZSTD_BUILD_PROGRAMS=OFF", "-DZSTD_BUILD_TESTS=OFF"],
            subdir="build/cmake", dry_run=dry_run)
        build_clib_windows(
            "libxml2", "https://github.com/GNOME/libxml2",
            prefix, config, arch, jobs,
            ["-DLIBXML2_WITH_ICONV=OFF", "-DLIBXML2_WITH_ZLIB=OFF",
             "-DLIBXML2_WITH_LZMA=OFF", "-DLIBXML2_WITH_PYTHON=OFF",
             "-DLIBXML2_WITH_PROGRAMS=OFF"],
            dry_run=dry_run)
        iio_opts = ["-DCMAKE_PREFIX_PATH=%s" % prefix,
                    "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
                    "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
                    "-DWITH_IIOD=OFF"]
        if config == "Debug":
            # libiio guards disabled backends with if (WITH_*_BACKEND) and
            # relies on the optimizer to drop the calls, so /Od fails to link.
            # Optimize but keep the debug runtime the rest of the build uses.
            iio_opts.append("-DCMAKE_C_FLAGS_DEBUG=/MDd /Zi /O1")
        build_clib_windows(
            "libiio", "https://github.com/analogdevicesinc/libiio",
            prefix, config, arch, jobs, iio_opts,
            branch="v0.26", dry_run=dry_run)
        normalize_iio_headers(prefix, dry_run)
        build_clib_windows(
            "libad9361", "https://github.com/analogdevicesinc/libad9361-iio",
            prefix, config, arch, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBIIO_INCLUDEDIR:PATH=%s" % os.path.join(prefix, "include"),
             "-DLIBIIO_LIBRARIES:PATH=%s" % os.path.join(prefix, "lib", "libiio.lib"),
             "-DBUILD_TESTS=OFF"],
            branch="v0.3", dry_run=dry_run)
    if "uhd" in selected:
        boost_root = install_boost_windows(prefix, arch, dry_run)
        boost_libdir = boost_lib_dir(boost_root, arch, dry_run).replace("\\", "/")
        boost_libpath = "/LIBPATH:%s" % boost_libdir
        ensure_mako(dry_run)
        git_clone("https://github.com/EttusResearch/uhd",
                  os.path.join(prefix, "src", "uhd"), dry_run, branch=UHD_TAG)
        patch_uhd_windows(os.path.join(prefix, "src", "uhd"), dry_run)
        build_clib_windows(
            "uhd", "https://github.com/EttusResearch/uhd",
            prefix, config, arch, jobs,
            ["-DBOOST_ROOT:PATH=%s" % boost_root,
             "-DBOOST_LIBRARYDIR:PATH=%s" % boost_lib_dir(boost_root, arch, dry_run),
             # USB transport (B100/B200/USRP1) needs libusb; the /LIBPATH
             # entries let MSVC auto-linking find the Boost binary libs,
             # which UHD's own Boost detection leaves off the link line.
             "-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DCMAKE_SHARED_LINKER_FLAGS=%s" % boost_libpath,
             "-DCMAKE_EXE_LINKER_FLAGS=%s" % boost_libpath,
             "-DUHD_IMAGES_DOWNLOAD=ON",
             "-DENABLE_PYTHON_API=OFF", "-DENABLE_EXAMPLES=OFF",
             "-DENABLE_TESTS=OFF"],
            subdir="host", branch=UHD_TAG, dry_run=dry_run)
    if "bladerf" in selected:
        usb_path = stage_libusb_windows(prefix, arch, dry_run)
        build_clib_windows(
            "bladeRF", "https://github.com/Nuand/bladeRF",
            prefix, config, arch, jobs,
            pthread_win32_defs + usb_single_defs +
            ["-DLIBUSB_PATH:PATH=%s" % usb_path,
             "-DTREAT_WARNINGS_AS_ERRORS=OFF"],
            subdir="host", dry_run=dry_run)
        # bladeRF installs its DLL beside its lib; mirror it to prefix bin
        # so the generic runtime staging picks it up.
        for dll in glob.glob(os.path.join(prefix, "lib", "bladeRF*.dll")):
            log("+ stage %s to prefix bin" % os.path.basename(dll))
            if not dry_run:
                shutil.copy(dll, os.path.join(prefix, "bin"))
    if "sdrplay" in selected:
        # The API runtime DLL (local install or prefix fetch) lands in
        # prefix bin so it sits beside the exe with everything else.
        log("+ stage %s to prefix bin" % os.path.basename(sdrplay_dll))
        if not dry_run:
            os.makedirs(os.path.join(prefix, "bin"), exist_ok=True)
            shutil.copy(sdrplay_dll, os.path.join(prefix, "bin"))
    lib_flags = {
        "rtlsdr": ("rtlsdr.lib", "rtl-sdr.h", "-DRTLSDR_LIBRARY:PATH=%s",
                   "-DRTLSDR_INCLUDE_DIR:PATH=%s"),
        "airspy": ("airspy.lib", "airspy.h", "-DLIBAIRSPY_LIBRARIES:PATH=%s",
                   "-DLIBAIRSPY_INCLUDE_DIRS:PATH=%s"),
        "airspyhf": ("airspyhf.lib", "airspyhf.h",
                     "-DLIBAIRSPYHF_LIBRARIES:PATH=%s",
                     "-DLIBAIRSPYHF_INCLUDE_DIRS:PATH=%s"),
        "hackrf": ("hackrf.lib", "hackrf.h", "-DLIBHACKRF_LIBRARY:PATH=%s",
                   "-DLIBHACKRF_INCLUDE_DIR:PATH=%s"),
    }
    libs = {}
    for key in selected:
        if key in lib_flags:
            lib, header, lib_flag, inc_flag = lib_flags[key]
            if dry_run:
                libs[key] = [lib_flag % find_prefix_file(prefix, lib,
                                                         missing=lib),
                             inc_flag % header_dir(prefix, header, dry_run)]
            else:
                libs[key] = [lib_flag % find_prefix_file(prefix, lib),
                             inc_flag % header_dir(prefix, header, dry_run)]
    if "sdrplay" in selected:
        libs["sdrplay"] = ["-DLIBSDRPLAY_INCLUDE_DIRS:PATH=%s" % sdrplay_inc,
                           "-DLIBSDRPLAY_LIBRARIES:PATH=%s" % sdrplay_lib]
    if "uhd" in selected:
        # SoapyUHD relies on the same Boost auto-linking as UHD itself, so
        # it needs the same BOOST_ROOT/LIBPATH hints to configure and link.
        libs["uhd"] = ["-DBOOST_ROOT:PATH=%s" % boost_root,
                       "-DBOOST_LIBRARYDIR:PATH=%s" % boost_libdir.replace("/", "\\"),
                       "-DCMAKE_SHARED_LINKER_FLAGS=%s" % boost_libpath,
                       "-DCMAKE_MODULE_LINKER_FLAGS=%s" % boost_libpath,
                       "-DCMAKE_EXE_LINKER_FLAGS=%s" % boost_libpath]
    # Pure Soapy modules: CMake project name and repo per module key (see
    # SOAPY_REPOS/SOAPY_NAMES), with optional per-module flags from libs.
    for key in selected:
        if key not in SOAPY_REPOS:
            continue
        soapy_module(SOAPY_NAMES[key], SOAPY_REPOS[key], prefix, config, jobs, arch,
                     dry_run, extra=libs.get(key))


def sys_header(candidates):
    """First existing header path from a list of absolute candidates."""
    for candidate in candidates:
        if os.path.isfile(candidate):
            return candidate
    return None


def first_glob(patterns):
    """First match across glob patterns, or None when nothing matches."""
    for pattern in patterns:
        matches = sorted(glob.glob(pattern))
        if matches:
            return matches[0]
    return None


def build_libusb_linux(prefix, jobs, from_source, dry_run=False):
    """Provide libusb on Linux: system package or autotools source build."""
    header = sys_header(["/usr/include/libusb-1.0/libusb.h",
                         "/usr/local/include/libusb-1.0/libusb.h"])
    if header and not from_source:
        log("using system libusb")
        lib = first_glob(["/usr/lib/x86_64-linux-gnu/libusb-1.0.so",
                       "/usr/lib/aarch64-linux-gnu/libusb-1.0.so",
                       "/usr/local/lib/libusb-1.0.so",
                       "/usr/lib/libusb-1.0.so"])
        return os.path.dirname(os.path.dirname(header)), lib
    if os.path.exists(stamp_path(prefix, "lib-libusb")):
        log("libusb already built; skipping")
    else:
        src = os.path.join(prefix, "src", "libusb")
        git_clone("https://github.com/libusb/libusb", src, dry_run)
        run(["sh", "autogen.sh"], cwd=src, dry_run=dry_run)
        run(["./configure", "--prefix=%s" % prefix], cwd=src, dry_run=dry_run)
        run(["make", "-j%s" % jobs], cwd=src, dry_run=dry_run)
        run(["make", "install"], cwd=src, dry_run=dry_run)
        mark_done(prefix, "lib-libusb", dry_run)
    return (os.path.join(prefix, "include"),
            os.path.join(prefix, "lib", "libusb-1.0.so"))


def build_fftw_linux(prefix, jobs, from_source, dry_run=False):
    """Provide single-precision FFTW: system package or source build."""
    header = sys_header(["/usr/include/fftw3.h",
                         "/usr/local/include/fftw3.h"])
    if header and not from_source:
        log("using system FFTW")
        return os.path.dirname(header), first_glob([
            "/usr/lib/x86_64-linux-gnu/libfftw3f.so",
            "/usr/lib/aarch64-linux-gnu/libfftw3f.so",
            "/usr/local/lib/libfftw3f.so", "/usr/lib/libfftw3f.so"])
    dest = os.path.join(prefix, "src", "fftw-%s" % FFTW_VERSION)
    if os.path.exists(stamp_path(prefix, "lib-fftw")):
        log("fftw already built; skipping")
    else:
        download("https://fftw.org/pub/fftw/fftw-%s.tar.gz" % FFTW_VERSION,
                 dest + ".tar.gz", dry_run)
        if not dry_run:
            with tarfile.open(dest + ".tar.gz") as archive:
                archive.extractall(os.path.join(prefix, "src"))
        run(["./configure", "--enable-float", "--enable-shared",
             "--prefix=%s" % prefix], cwd=dest, dry_run=dry_run)
        run(["make", "-j%s" % jobs], cwd=dest, dry_run=dry_run)
        run(["make", "install"], cwd=dest, dry_run=dry_run)
        mark_done(prefix, "lib-fftw", dry_run)
    return os.path.join(prefix, "include"), os.path.join(prefix, "lib", "libfftw3f.so")


def normalize_libusb_headers(usb_inc, prefix, dry_run=False):
    """Mirror libusb headers under prefix/include in both layouts.

    Projects disagree on <libusb.h> vs <libusb-1.0/libusb.h>; the prefix
    copy provides both so every finder is satisfied. Returns the prefix
    include dir for all LIBUSB_*_INCLUDE_* flags.
    """
    dest_top = os.path.join(prefix, "include")
    subdir = os.path.join(usb_inc, "libusb-1.0", "libusb.h")
    bare_src = os.path.join(usb_inc, "libusb.h")
    if not os.path.isfile(bare_src):
        # Synthesize the bare header from the subdir one; libusb.h is
        # self-contained and does not depend on its location.
        bare_src = subdir
    pairs = [(subdir, os.path.join(dest_top, "libusb-1.0", "libusb.h")),
             (bare_src, os.path.join(dest_top, "libusb.h"))]
    if dry_run:
        log("+ mirror libusb headers into %s" % dest_top)
        return dest_top
    for src, dest in pairs:
        if os.path.isfile(src) and not os.path.isfile(dest):
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copy(src, dest)
    return dest_top


def normalize_iio_headers(prefix, dry_run=False):
    """Mirror the flat MSVC libiio header into the iio/ subdir layout.

    libiio installs include/iio.h on Windows but the iio/ subdirectory
    layout elsewhere; libad9361 includes <iio/iio.h>, so provide it when
    absent. The header is self-contained, like the libusb mirror above.
    """
    dest_top = os.path.join(prefix, "include")
    if dry_run:
        log("+ normalize libiio headers under %s" % dest_top)
        return
    flat = os.path.join(dest_top, "iio.h")
    nested = os.path.join(dest_top, "iio", "iio.h")
    pairs = [(flat, nested), (nested, flat)]
    for src, dest in pairs:
        if os.path.isfile(src) and not os.path.isfile(dest):
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copy(src, dest)


def find_sdrplay_api_linux():
    """Usable system SDRplay API install as (include dir, lib), else None.

    Both a header and a linkable library must exist; a header-only
    install falls through to the prefix fetch.
    """
    header = sys_header(["/usr/include/sdrplay_api.h",
                         "/usr/local/include/sdrplay_api.h"])
    lib = first_glob(["/usr/lib/x86_64-linux-gnu/libsdrplay_api.so",
                      "/usr/lib/aarch64-linux-gnu/libsdrplay_api.so",
                      "/usr/local/lib/libsdrplay_api.so",
                      "/usr/lib/libsdrplay_api.so"])
    if header is None or lib is None:
        return None
    return os.path.dirname(header), lib


def fetch_sdrplay_api_linux(prefix, dry_run=False):
    """Unpack the vendor SDRplay API .run into the prefix (no root).

    Makeself extract-only mode drops the payload without running the
    installer; headers go to prefix/include and the versioned .so plus
    runtime/linker symlinks to prefix/lib. Returns (include dir, lib).
    """
    tag = "sdrplay-api"
    runfile = os.path.join(
        prefix, "src", "SDRplayAPI-Linux-%s.run" % SDRPLAY_API_VERSION)
    unpack = os.path.join(prefix, "src",
                          "sdrplay-api-%s" % SDRPLAY_API_VERSION)
    if stamp_valid(prefix, tag, SDRPLAY_API_VERSION, adopt=False):
        log("sdrplay api already fetched; skipping")
    else:
        download(SDRPLAY_API_URLS["linux"], runfile, dry_run)
        log("+ extract SDRplay API payload")
        run(["sh", runfile, "--target", unpack, "--noexec"],
            dry_run=dry_run)
        if not dry_run:
            subdir = {"x86_64": "amd64", "AMD64": "amd64",
                      "aarch64": "arm64", "arm64": "arm64",
                      "ARM64": "arm64", "armv7l": "armhf",
                      "armv6l": "armhf"}.get(platform.machine())
            if subdir is None:
                sys.exit("error: unsupported architecture for SDRplay API: %s"
                         % platform.machine())
            os.makedirs(os.path.join(prefix, "include"), exist_ok=True)
            os.makedirs(os.path.join(prefix, "lib"), exist_ok=True)
            for header in glob.glob(os.path.join(unpack, "inc", "*.h")):
                shutil.copy(header, os.path.join(prefix, "include"))
            full = "libsdrplay_api.so.%s" % SDRPLAY_API_VERSION
            shutil.copy(os.path.join(unpack, subdir, full),
                        os.path.join(prefix, "lib", full))
            for link in ("libsdrplay_api.so.3", "libsdrplay_api.so"):
                target = os.path.join(prefix, "lib", link)
                if os.path.islink(target) or os.path.exists(target):
                    os.remove(target)
                os.symlink(full, target)
        mark_done(prefix, tag, dry_run, SDRPLAY_API_VERSION)
    return (os.path.join(prefix, "include"),
            os.path.join(prefix, "lib", "libsdrplay_api.so"))


def sdrplay_api_linux(prefix, dry_run=False):
    """Headers/lib for the SDRplay API: system install when usable,
    else a prefix-local fetch. Returns (include dir, lib)."""
    found = find_sdrplay_api_linux()
    if found is not None:
        return found
    return fetch_sdrplay_api_linux(prefix, dry_run)


def find_sdrplay_api_macos():
    """Usable local SDRplay API install as (include dir, lib), else None.

    The vendor .pkg installs a versioned tree under /Library; both a
    header and the library must exist or the prefix fetch runs instead.
    """
    header = first_glob(
        ["/Library/SDRplayAPI/*/include/sdrplay_api.h"])
    lib = first_glob(["/Library/SDRplayAPI/*/lib/libsdrplay_api.*"])
    if header is None or lib is None:
        return None
    return os.path.dirname(header), lib


def fetch_sdrplay_api_macos(prefix, dry_run=False):
    """Unpack the vendor SDRplay API .pkg into the prefix (no sudo).

    pkgutil expands the package and tar reads the cpio Payload; the
    library and headers are globbed out (robust to the versioned
    payload layout) into prefix/lib and prefix/include.
    Returns (include dir, lib).
    """
    tag = "sdrplay-api"
    pkg = os.path.join(prefix, "src",
                       "SDRplayAPI-macOS-%s.pkg" % SDRPLAY_API_VERSION)
    unpack = os.path.join(prefix, "src",
                          "sdrplay-api-%s" % SDRPLAY_API_VERSION)
    if stamp_valid(prefix, tag, SDRPLAY_API_VERSION, adopt=False):
        log("sdrplay api already fetched; skipping")
    else:
        download(SDRPLAY_API_URLS["macos"], pkg, dry_run)
        require("pkgutil", dry_run)
        require("tar", dry_run)
        log("+ expand SDRplay API package")
        run(["pkgutil", "--expand", pkg, unpack], dry_run=dry_run)
        if not dry_run:
            payload = first_glob([os.path.join(unpack, "Payload"),
                                  os.path.join(unpack, "*", "Payload")])
            if payload is None:
                sys.exit("error: no Payload in expanded SDRplay API package")
            payload_dir = unpack + "-payload"
            os.makedirs(payload_dir, exist_ok=True)
            run(["tar", "-xzf", payload, "-C", payload_dir])
            lib = None
            for pattern in (os.path.join(payload_dir, "**",
                                         "libsdrplay_api.*"),):
                matches = sorted(glob.glob(pattern, recursive=True))
                matches = [path for path in matches
                           if os.path.isfile(path)]
                if matches:
                    lib = matches[0]
                    break
            header = None
            for pattern in (os.path.join(payload_dir, "**",
                                         "sdrplay_api.h"),):
                matches = sorted(glob.glob(pattern, recursive=True))
                if matches:
                    header = os.path.dirname(matches[0])
                    break
            if lib is None or header is None:
                sys.exit("error: SDRplay API payload lacks lib or headers")
            os.makedirs(os.path.join(prefix, "lib"), exist_ok=True)
            os.makedirs(os.path.join(prefix, "include"), exist_ok=True)
            installed = os.path.join(prefix, "lib", os.path.basename(lib))
            shutil.copy(lib, installed)
            # The library's install name is @rpath/libsdrplay_api.so.3;
            # link it so load-path normalization and fixup_bundle resolve.
            compat = os.path.join(prefix, "lib", "libsdrplay_api.so.3")
            if (os.path.basename(installed) != "libsdrplay_api.so.3"
                    and not os.path.islink(compat)
                    and not os.path.exists(compat)):
                os.symlink(os.path.basename(installed), compat)
            for name in glob.glob(os.path.join(header, "*.h")):
                shutil.copy(name, os.path.join(prefix, "include"))
        mark_done(prefix, tag, dry_run, SDRPLAY_API_VERSION)
    if dry_run:
        return (os.path.join(prefix, "include"),
                os.path.join(prefix, "lib", "libsdrplay_api.so"))
    lib = first_glob([os.path.join(prefix, "lib", "libsdrplay_api.*")])
    if lib is None:
        sys.exit("error: SDRplay API library missing from prefix lib")
    return os.path.join(prefix, "include"), lib


def sdrplay_api_macos(prefix, dry_run=False):
    """Headers/lib for the SDRplay API: local install when usable,
    else a prefix-local fetch. Returns (include dir, lib)."""
    found = find_sdrplay_api_macos()
    if found is not None:
        return found
    return fetch_sdrplay_api_macos(prefix, dry_run)


def build_modules_linux(prefix, config, jobs, selected, from_source,
                        dry_run=False):
    """Build the selected C libraries and SoapySDR modules for Linux.

    Generic dependencies (libusb, FFTW, libxml2, zstd) prefer system
    packages unless from_source forces source builds; device libraries
    always build from source. Mirrors build_modules_windows.
    """
    selected = [key for key in SUPPORTED_MODULES if key in set(selected)]
    sdrplay_inc = sdrplay_lib = ""
    if "sdrplay" in selected:
        sdrplay_inc, sdrplay_lib = sdrplay_api_linux(prefix, dry_run)
    if not selected:
        return
    need_usb = set(selected) & {"rtlsdr", "airspy", "airspyhf", "hackrf",
                               "limesuite", "bladerf", "pluto", "uhd"}
    if need_usb:
        usb_inc, usb_lib = build_libusb_linux(prefix, jobs, from_source, dry_run)
        usb_inc = normalize_libusb_headers(usb_inc, prefix, dry_run)
    else:
        usb_inc = usb_lib = ""
    usb_defs = ["-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
                "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    usb_single_defs = ["-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
                       "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    if "hackrf" in selected:
        fftw_inc, fftw_lib = build_fftw_linux(prefix, jobs, from_source, dry_run)
        build_clib_windows(
            "hackrf", "https://github.com/greatscottgadgets/hackrf",
            prefix, config, None, jobs,
            ["-DFFTW_LIBRARIES=%s" % fftw_lib,
             "-DFFTW_INCLUDES=%s" % fftw_inc,
             # udev rules target /etc and need root; the AppImage/CI
             # install must stay inside the prefix.
             "-DINSTALL_UDEV_RULES=OFF",
             "-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            subdir="host", dry_run=dry_run)
    if "rtlsdr" in selected:
        build_clib_windows(
            "librtlsdr", "https://github.com/rtlsdrblog/rtl-sdr-blog",
            prefix, config, None, jobs,
            # Detach the DVB kernel driver so the dongle opens even when
            # dvb_usb_rtl28xxu has claimed it (Debian builds enable this).
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DDETACH_KERNEL_DRIVER=ON"] + usb_defs,
            dry_run=dry_run)
    if "airspy" in selected:
        build_clib_windows(
            "airspyone_host", "https://github.com/airspy/airspyone_host",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            dry_run=dry_run)
    if "airspyhf" in selected:
        build_clib_windows(
            "airspyhf", "https://github.com/airspy/airspyhf",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            dry_run=dry_run)
    if "limesuite" in selected:
        git_clone("https://github.com/myriadrf/LimeSuite",
                  os.path.join(prefix, "src", "LimeSuite"), dry_run)
        patch_limesuite_rpath(os.path.join(prefix, "src", "LimeSuite"), dry_run)
        build_clib_windows(
            "LimeSuite", "https://github.com/myriadrf/LimeSuite",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             # This build produces both prefix/lib/*.so ($ORIGIN) and the
             # Soapy module two dirs deeper ($ORIGIN/../../lib).
             "-DCMAKE_INSTALL_RPATH=$ORIGIN;$ORIGIN/../../lib",
             "-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON",
             # Defaults to -march=native, which breaks on older CPUs.
             "-DENABLE_SIMD_FLAGS=none",
             "-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARY:PATH=%s" % usb_lib],
            dry_run=dry_run)
    if "pluto" in selected:
        zstd_inc = sys_header(["/usr/include/zstd.h",
                               "/usr/local/include/zstd.h"])
        if zstd_inc and not from_source:
            log("using system zstd")
        else:
            build_clib_windows(
                "zstd", "https://github.com/facebook/zstd",
                prefix, config, None, jobs,
                ["-DZSTD_BUILD_PROGRAMS=OFF", "-DZSTD_BUILD_TESTS=OFF"],
                subdir="build/cmake", dry_run=dry_run)
        xml_inc = sys_header(["/usr/include/libxml2/libxml/parser.h",
                              "/usr/local/include/libxml2/libxml/parser.h"])
        if xml_inc and not from_source:
            log("using system libxml2")
        else:
            build_clib_windows(
                "libxml2", "https://github.com/GNOME/libxml2",
                prefix, config, None, jobs,
                ["-DLIBXML2_WITH_ICONV=OFF", "-DLIBXML2_WITH_ZLIB=OFF",
                 "-DLIBXML2_WITH_LZMA=OFF", "-DLIBXML2_WITH_PYTHON=OFF",
                 "-DLIBXML2_WITH_PROGRAMS=OFF"],
                dry_run=dry_run)
        build_clib_windows(
            "libiio", "https://github.com/analogdevicesinc/libiio",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             # udev rule targets /lib and needs root; keep install in-prefix.
             "-DINSTALL_UDEV_RULE=OFF",
             # DNS-SD discovery needs Avahi; USB Pluto use does not.
             "-DHAVE_DNS_SD=OFF",
             "-DWITH_IIOD=OFF"],
            branch="v0.26", dry_run=dry_run)
        # v0.3 always builds its test/ programs, which include <iio/iio.h>.
        normalize_iio_headers(prefix, dry_run)
        build_clib_windows(
            "libad9361", "https://github.com/analogdevicesinc/libad9361-iio",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBIIO_INCLUDEDIR:PATH=%s" % os.path.join(prefix, "include"),
             "-DLIBIIO_LIBRARIES:PATH=%s" % os.path.join(prefix, "lib", "libiio.so"),
             "-DBUILD_TESTS=OFF"],
            branch="v0.3", dry_run=dry_run)
    if "uhd" in selected:
        ensure_mako(dry_run)
        git_clone("https://github.com/EttusResearch/uhd",
                  os.path.join(prefix, "src", "uhd"), dry_run, branch=UHD_TAG)
        build_clib_windows(
            "uhd", "https://github.com/EttusResearch/uhd",
            prefix, config, None, jobs,
            ["-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DUHD_IMAGES_DOWNLOAD=ON",
             "-DENABLE_PYTHON_API=OFF", "-DENABLE_EXAMPLES=OFF",
             "-DENABLE_TESTS=OFF"],
            subdir="host", branch=UHD_TAG, dry_run=dry_run)
    if "bladerf" in selected:
        build_clib_windows(
            "bladeRF", "https://github.com/Nuand/bladeRF",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs +
            [# udev rules and shell completions target /etc and /usr/share
             # and need root; keep the install inside the prefix.
             "-DINSTALL_UDEV_RULES=OFF",
             "-DINSTALL_SHELL_COMPLETIONS=OFF",
             "-DTREAT_WARNINGS_AS_ERRORS=OFF"],
            subdir="host", dry_run=dry_run)
    libs = {
        "rtlsdr": (["-DRTLSDR_LIBRARY:PATH=%s" % find_prefix_file(prefix, "librtlsdr.so"),
                    "-DRTLSDR_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "rtl-sdr.h", dry_run)]
                   if not dry_run else
                   ["-DRTLSDR_LIBRARY:PATH=%s" % find_prefix_file(
                       prefix, "librtlsdr.so", missing="librtlsdr.so"),
                    "-DRTLSDR_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "rtl-sdr.h", dry_run)]),
        "airspy": (["-DLIBAIRSPY_LIBRARIES:PATH=%s" % find_prefix_file(prefix, "libairspy.so"),
                    "-DLIBAIRSPY_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspy.h", dry_run)]
                   if not dry_run else
                   ["-DLIBAIRSPY_LIBRARIES:PATH=%s" % find_prefix_file(
                       prefix, "libairspy.so", missing="libairspy.so"),
                    "-DLIBAIRSPY_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspy.h", dry_run)]),
        "airspyhf": (["-DLIBAIRSPYHF_LIBRARIES:PATH=%s" % find_prefix_file(prefix, "libairspyhf.so"),
                      "-DLIBAIRSPYHF_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspyhf.h", dry_run)]
                     if not dry_run else
                     ["-DLIBAIRSPYHF_LIBRARIES:PATH=%s" % find_prefix_file(
                         prefix, "libairspyhf.so", missing="libairspyhf.so"),
                      "-DLIBAIRSPYHF_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspyhf.h", dry_run)]),
        "hackrf": (["-DLIBHACKRF_LIBRARY:PATH=%s" % find_prefix_file(prefix, "libhackrf.so"),
                    "-DLIBHACKRF_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "hackrf.h", dry_run)]
                   if not dry_run else
                   ["-DLIBHACKRF_LIBRARY:PATH=%s" % find_prefix_file(
                       prefix, "libhackrf.so", missing="libhackrf.so"),
                    "-DLIBHACKRF_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "hackrf.h", dry_run)]),
    }
    if "sdrplay" in selected:
        libs["sdrplay"] = ["-DLIBSDRPLAY_INCLUDE_DIRS:PATH=%s" % sdrplay_inc,
                           "-DLIBSDRPLAY_LIBRARIES:PATH=%s" % sdrplay_lib]
    if "audio" in selected:
        # SoapyAudio backends: PulseAudio is the desktop default; ALSA and
        # JACK cover non-Pulse and pro-audio setups. OSS has no link
        # library on Linux, so it stays off.
        if not dry_run:
            alsa_inc = sys_header(["/usr/include/alsa/asoundlib.h",
                                   "/usr/local/include/alsa/asoundlib.h"])
            if alsa_inc is None:
                sys.exit("error: alsa/asoundlib.h not found; install ALSA development files (e.g. libasound2-dev)")
            jack_inc = sys_header(["/usr/include/jack/jack.h",
                                   "/usr/local/include/jack/jack.h"])
            if jack_inc is None:
                sys.exit("error: jack/jack.h not found; install JACK development files (e.g. libjack-jackd2-dev)")
            jack_lib = first_glob(["/usr/lib/x86_64-linux-gnu/libjack.so",
                                   "/usr/lib/aarch64-linux-gnu/libjack.so",
                                   "/usr/local/lib/libjack.so",
                                   "/usr/lib/libjack.so"])
            if jack_lib is None:
                sys.exit("error: libjack.so not found; install JACK development files (e.g. libjack-jackd2-dev)")
            jack_inc = os.path.dirname(jack_inc)
        else:
            jack_inc = "/usr/include"
            jack_lib = "libjack.so"
        libs["audio"] = ["-DUSE_AUDIO_PULSE=ON",
                         "-DUSE_AUDIO_ALSA=ON",
                         "-DUSE_AUDIO_JACK=ON",
                         "-DJACK_INCLUDE_DIRS:PATH=%s" % jack_inc,
                         "-DJACK_LIBRARIES:PATH=%s" % jack_lib]
    for key in selected:
        if key not in SOAPY_REPOS:
            continue
        soapy_module(SOAPY_NAMES[key], SOAPY_REPOS[key], prefix, config, jobs, None,
                     dry_run, extra=libs.get(key))


def system_soapy_found():
    """True when a distro SoapySDR is usable: tool or CMake config present.

    The utility binary lives in a separate package from the dev files, so
    either one counts as evidence of an installed SoapySDR.
    """
    if shutil.which("SoapySDRUtil") is not None:
        return True
    return first_glob(["/usr/lib/*/cmake/SoapySDR/SoapySDRConfig*.cmake",
                       "/usr/share/cmake/SoapySDR/SoapySDRConfig*.cmake",
                       "/usr/local/lib/*/cmake/SoapySDR/SoapySDRConfig*.cmake",
                       "/usr/local/share/cmake/SoapySDR/SoapySDRConfig*.cmake"]) is not None


def system_hamlib_found():
    """True when hamlib development files are where Findhamlib.cmake looks.

    The Linux presets require hamlib, so a missing header otherwise only
    surfaces at the app configure, after every dependency has been built.
    """
    return first_glob(["/usr/include/hamlib/rig.h",
                       "/usr/local/include/hamlib/rig.h",
                       "/opt/local/include/hamlib/rig.h"]) is not None


def system_libdecor_found():
    """True when libdecor development files are available.

    SDL silently builds its Wayland backend without client-side decorations
    when they are missing, leaving windows title-bar-less on compositors that
    do not provide server-side decorations (GNOME), so the build requires it.
    """
    if shutil.which("pkg-config") is None:
        return False
    proc = subprocess.run(["pkg-config", "--exists", "libdecor-0"],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return proc.returncode == 0


def system_wayland_found():
    """True when Wayland client development files are available.

    SDL only builds its Wayland backend against them; without them the
    build is X11-only and libdecor is irrelevant.
    """
    if shutil.which("pkg-config") is None:
        return False
    proc = subprocess.run(["pkg-config", "--exists", "wayland-client"],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return proc.returncode == 0


def build_tests(args, target, dry_run=False):
    """Configure a separate tests-only build dir, build and run the suite.

    Assumes dependencies are already available (same as CI): the top-level
    configure still needs SoapySDR and liquid-dsp findable even though the
    test target itself links neither.
    """
    prefix = os.path.abspath(args.deps_prefix or default_prefix())
    testdir = os.path.join(ROOT, "build", "tests")
    cmd = ["cmake", "-S", ROOT, "-B", testdir, "-DBUILD_TESTING=ON",
           "-DCMAKE_PREFIX_PATH=%s" % prefix]
    if target == "windows":
        liquid_lib = os.path.join(prefix, "lib", "liquid.lib")
        if not os.path.exists(liquid_lib) and not dry_run:
            sys.exit("error: liquid-dsp is not built; rerun without --skip-deps")
        wsjtx_lib = os.path.join(prefix, "lib", "wsjtx.lib")
        if not os.path.exists(wsjtx_lib) and not dry_run:
            sys.exit("error: libwsjtx is not built; rerun without --skip-deps")
        cmd += ["-G", vs_generator(), "-A", args.arch,
                "-DSOAPY_SDR_ROOT=%s" % prefix,
                "-DLIQUID_INCLUDES=%s" % os.path.join(prefix, "include"),
                "-DLIQUID_LIBRARIES=%s" % liquid_lib,
                "-DLIQUID_BUILTINS_LIB=%s" % os.path.join(prefix, "lib", "clang_rt.builtins.lib"),
                "-DWSJTX_INCLUDES=%s" % os.path.join(prefix, "include"),
                "-DWSJTX_LIBRARIES=%s" % wsjtx_lib]
    else:
        cmd += ["-DCMAKE_BUILD_TYPE=%s" % args.config]
    if target == "macos":
        cmd += ["-DSoapySDR_DIR=%s" % find_soapysdr_cmake(prefix, dry_run)]
    run_configure(testdir, cmd, dry_run)
    build_cmd = ["cmake", "--build", testdir, "--target", "cubicsdr_tests"]
    if target == "windows":
        build_cmd += ["--config", args.config]
    else:
        build_cmd += ["-j", str(args.jobs)]
    run(build_cmd, dry_run=dry_run)
    ctest_cmd = ["ctest", "--test-dir", testdir, "--output-on-failure"]
    ctest_env = None
    if target == "windows":
        ctest_cmd += ["-C", args.config]
        # The test binary links the shared libwsjtx import library;
        # its DLL resolves from the prefix bindir at runtime.
        ctest_env = {"PATH": os.path.join(prefix, "bin") + os.pathsep
                     + os.environ.get("PATH", "")}
    run(ctest_cmd, dry_run=dry_run, env=ctest_env)


def build_linux(args, dry_run=False, preset=None):
    """Full Linux build: deps, Soapy modules, then the app preset.

    System SoapySDR is preferred; liquid-dsp is always built since no
    distro packages it. Modules install into the prefix; the AppImage
    flow stages them into the AppDir instead (see build_appimage).
    """
    for prog in ["cmake", "git", "make"]:
        require(prog, dry_run)
    if not dry_run and not system_hamlib_found():
        sys.exit("error: hamlib development files not found; install them "
                 "first (libhamlib-dev on Debian/Ubuntu, hamlib on Arch, "
                 "hamlib-devel on Fedora). --build-deps does not build hamlib.")
    if (not dry_run and not os.environ.get("CUBICSDR_NO_LIBDECOR")
            and system_wayland_found() and not system_libdecor_found()):
        sys.exit("error: libdecor-0 development files not found; the build "
                 "would have no Wayland window title bar. Install "
                 "libdecor-0-dev and a decoration plugin "
                 "(libdecor-0-plugin-1-cairo or libdecor-0-plugin-1-gtk), "
                 "or set CUBICSDR_NO_LIBDECOR=1 to build without them.")
    prefix = os.path.abspath(args.deps_prefix or default_prefix())
    if not args.skip_deps:
        if args.build_deps:
            build_liquid(prefix, args.jobs, dry_run)
            build_libwsjtx(prefix, args.config, args.jobs, dry_run=dry_run)
            build_soapy(prefix, args.config, args.jobs, dry_run=dry_run)
        else:
            if dry_run:
                log("would use system SoapySDR")
            else:
                if not system_soapy_found():
                    sys.exit("error: system SoapySDR (libsoapysdr-dev) not found; install the dev "
                             "packages (see the apt list in "
                             ".circleci/config.yml) or pass --build-deps")
                log("using system SoapySDR")
            build_liquid(prefix, args.jobs, dry_run)
            build_libwsjtx(prefix, args.config, args.jobs, dry_run=dry_run)
        build_modules_linux(prefix, args.config, args.jobs,
                            selected_modules(args.modules), args.build_deps,
                            dry_run)
    normalize_liquid_linux(prefix, dry_run)
    if preset is None:
        preset = "linux-deb" if args.package == "deb" else "linux"
    run_configure(os.path.join(ROOT, "build", preset),
                  ["cmake", "--preset", preset,
                   "-DCMAKE_BUILD_TYPE=%s" % args.config]
                  + digital_lab_flag(args),
                  dry_run,
                  env={"CMAKE_PREFIX_PATH": prefix})
    run(["cmake", "--build", "--preset", preset, "-j", str(args.jobs)], dry_run=dry_run)
    if args.package == "deb":
        run(["cpack", "-G", "DEB"], cwd=os.path.join(ROOT, "build", preset),
            dry_run=dry_run)


def build_windows(args, dry_run=False):
    """Full Windows build: deps, modules, app preset, runtime staging.

    --package nsis additionally configures the installer flags and runs
    CPack; --skip-app stops after module staging for fast module iteration.
    """
    for prog in ["cmake", "git"]:
        require(prog, dry_run)
    prefix = os.path.abspath(args.deps_prefix or default_prefix())
    extra = []
    if not args.skip_deps:
        build_soapy(prefix, args.config, args.jobs, arch=args.arch, dry_run=dry_run)
        hamlib_lib, hamlib_include = fetch_hamlib_windows(prefix, args.arch, dry_run)
        build_pthreads_windows(prefix, args.config, args.arch, dry_run)
        build_liquid_windows(prefix, args.config, args.arch, args.jobs, dry_run)
        build_libwsjtx(prefix, args.config, args.jobs, arch=args.arch,
                        dry_run=dry_run)
    else:
        hamlib_lib = ""
        hamlib_include = ""
    extra += ["-DPTHREADS_WIN32_INCLUDE_DIR=%s"
              % os.path.join(prefix, "src",
                             "pthread-win32-%s" % PTHREADS_VERSION)]
    if args.package == "nsis":
        ensure_nsis(dry_run)
        redist = fetch_vc_redist(prefix, args.arch, dry_run)
        extra += ["-DBUILD_INSTALLER=ON", "-DBUNDLE_SOAPY_MODS=ON",
                  "-DSOAPY_SDR_ROOT=%s" % prefix,
                  "-DBUNDLE_MSVC_REDIST=%s" % redist]
    if hamlib_lib:
        extra += ["-DHAMLIB_LIBRARY=%s" % hamlib_lib,
                  "-DHAMLIB_INCLUDE_DIR=%s" % hamlib_include]
    liquid_lib = os.path.join(prefix, "lib", "liquid.lib")
    if not os.path.exists(liquid_lib) and not dry_run:
        sys.exit("error: liquid-dsp is not built; rerun without --skip-deps")
    wsjtx_lib = os.path.join(prefix, "lib", "wsjtx.lib")
    if not os.path.exists(wsjtx_lib) and not dry_run:
        sys.exit("error: libwsjtx is not built; rerun without --skip-deps")
    extra += ["-DLIQUID_INCLUDES=%s" % os.path.join(prefix, "include"),
              "-DLIQUID_LIBRARIES=%s" % liquid_lib,
              "-DLIQUID_BUILTINS_LIB=%s" % os.path.join(prefix, "lib", "clang_rt.builtins.lib"),
              "-DWSJTX_INCLUDES=%s" % os.path.join(prefix, "include"),
              "-DWSJTX_LIBRARIES=%s" % wsjtx_lib]
    build_modules_windows(prefix, args.config, args.arch, args.jobs,
                          selected_modules(args.modules), args.dry_run)
    if VS_VERSION == 17:
        preset = "windows-x86-vs2022" if args.arch == "Win32" else "windows-vs2022"
    else:
        preset = "windows-x86" if args.arch == "Win32" else "windows"
    if not args.skip_app:
        run_configure(os.path.join(ROOT, "build", preset),
                      ["cmake", "--preset", preset] + extra + digital_lab_flag(args),
                      dry_run, env={"CUBICSDR_SOAPY": prefix})
        run(["cmake", "--build", "--preset", preset, "--config", args.config,
             "-j", str(args.jobs)], dry_run=dry_run)
    out = os.path.join(ROOT, "build", preset,
                       "x64" if args.arch == "x64" else "x86")
    stage_runtime_windows(prefix, out, args.dry_run)
    if args.package == "nsis" and not args.skip_app:
        run(["cpack", "-G", "NSIS", "-C", args.config],
            cwd=os.path.join(ROOT, "build", preset), dry_run=dry_run)


def macos_build_flags(target, min_version=None):
    """Architecture selection for macOS builds.

    Returns (env, host): extra environment pinning the architecture and
    the autoconf --host triplet (None for native builds).
    CMAKE_OSX_ARCHITECTURES is always pinned: the runners provide their
    own default, which would otherwise leak a second -arch into CMake
    builds and produce fat binaries that fail to link against the
    thin cross-built dependencies. min_version pins the deployment
    target as well: MACOSX_DEPLOYMENT_TARGET plus an explicit
    -mmacosx-version-min in every flag var, so the autotools and CMake
    dependency builds (which otherwise default to the runner SDK's
    release and ship binaries that refuse to load on older systems)
    stay compatible with older macOS releases.
    """
    native = platform.machine().replace("aarch64", "arm64")
    want = "native" if target in (None, "native") else \
        target.replace("aarch64", "arm64")
    if want == "native":
        want = native
    env = {"CMAKE_OSX_ARCHITECTURES": want}
    if min_version is not None:
        env["MACOSX_DEPLOYMENT_TARGET"] = min_version
    if want == native and min_version is None:
        return env, None
    arch = "-arch %s" % want if want != native else ""
    if min_version is not None:
        arch = ("%s -mmacosx-version-min=%s" % (arch, min_version)).strip()
    for var in ("CFLAGS", "CXXFLAGS", "OBJCFLAGS", "OBJCXXFLAGS", "LDFLAGS"):
        existing = os.environ.get(var, "")
        env[var] = ("%s %s" % (existing, arch)).strip()
    if want == native:
        return env, None
    return env, "%s-apple-darwin" % want


def with_link_path(env, lib_dir):
    """Append a library dir to LDFLAGS in an env mapping.

    Several device libraries resolve libusb via pkg-config but drop its
    -L flag on the link line (their -D hints are shadowed by pkg-config
    variables); the extra -L keeps the library resolvable without
    touching their build files. The linked dylib still records its
    absolute install name, so fixup_bundle keeps working.
    """
    env = dict(env or {})
    existing = env.get("LDFLAGS", "")
    env["LDFLAGS"] = ("%s -L%s" % (existing, lib_dir)).strip()
    return env


def brew_lib_dirs(header_suffix, lib_suffix, formula, prefix,
                  dry_run=False):
    """Locate a Homebrew dependency's include and lib directories.

    build_macos installs these via brew; both the Apple Silicon
    (/opt/homebrew) and Intel (/usr/local) prefixes are honored. In a
    dry run the filesystem is never touched, so placeholder paths in
    the same shape are returned for command previewing.
    """
    if dry_run:
        return (os.path.join(prefix, "include"),
                os.path.join(prefix, "lib", lib_suffix))
    header = sys_header([
        "/opt/homebrew/opt/%s/include/%s" % (formula, header_suffix),
        "/usr/local/opt/%s/include/%s" % (formula, header_suffix)])
    if header is None:
        sys.exit("error: %s not found; run without --skip-deps first "
                 "(brew install %s)" % (header_suffix, formula))
    lib = first_glob([
        "/opt/homebrew/opt/%s/lib/%s" % (formula, lib_suffix),
        "/usr/local/opt/%s/lib/%s" % (formula, lib_suffix)])
    if lib is None:
        sys.exit("error: %s not found; run without --skip-deps first "
                 "(brew install %s)" % (lib_suffix, formula))
    return os.path.dirname(os.path.dirname(header)), lib


def build_libusb_macos(prefix, jobs, dry_run=False, env=None, host=None):
    """Autotools-build libusb into the prefix for macOS cross-compiles.

    Homebrew bottles are host-arch only, so cross builds compile the
    pinned release tarball with the target --host triplet. Returns the
    prefix include dir and library for LIBUSB_* flags.
    """
    key = stamp_key(macos_stamp_parts(env, host) or [])
    floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET")
    if stamp_valid(prefix, "lib-libusb", key,
                   adopt=not dry_run and floor is None):
        log("libusb already built; skipping")
    else:
        if os.path.exists(stamp_path(prefix, "lib-libusb")):
            log("libusb flags changed; rebuilding")
        dest = os.path.join(prefix, "src", "libusb-%s" % LIBUSB_VERSION)
        download("https://github.com/libusb/libusb/releases/download/"
                 "v%s/libusb-%s.tar.bz2" % (LIBUSB_VERSION, LIBUSB_VERSION),
                 dest + ".tar.bz2", dry_run)
        if not dry_run:
            with tarfile.open(dest + ".tar.bz2") as archive:
                archive.extractall(os.path.join(prefix, "src"))
        cmd = ["./configure", "--prefix=%s" % prefix]
        if host is not None:
            cmd += ["--host=%s" % host]
        run(cmd, cwd=dest, dry_run=dry_run, env=env)
        run(["make", "-j%s" % jobs], cwd=dest, dry_run=dry_run, env=env)
        run(["make", "install"], cwd=dest, dry_run=dry_run, env=env)
        mark_done(prefix, "lib-libusb", dry_run, key)
    return (os.path.join(prefix, "include"),
            os.path.join(prefix, "lib", "libusb-1.0.dylib"))


def build_fftw_macos(prefix, jobs, dry_run=False, env=None, host=None):
    """Source-build single-precision FFTW for macOS cross-compiles."""
    dest = os.path.join(prefix, "src", "fftw-%s" % FFTW_VERSION)
    key = stamp_key(macos_stamp_parts(env, host) or [])
    floor = (env or {}).get("MACOSX_DEPLOYMENT_TARGET")
    if stamp_valid(prefix, "lib-fftw", key,
                   adopt=not dry_run and floor is None):
        log("fftw already built; skipping")
    else:
        if os.path.exists(stamp_path(prefix, "lib-fftw")):
            log("fftw flags changed; rebuilding")
        download("https://fftw.org/pub/fftw/fftw-%s.tar.gz" % FFTW_VERSION,
                 dest + ".tar.gz", dry_run)
        if not dry_run:
            with tarfile.open(dest + ".tar.gz") as archive:
                archive.extractall(os.path.join(prefix, "src"))
        cmd = ["./configure", "--enable-float", "--enable-shared",
               "--prefix=%s" % prefix]
        if host is not None:
            cmd += ["--host=%s" % host]
        run(cmd, cwd=dest, dry_run=dry_run, env=env)
        run(["make", "-j%s" % jobs], cwd=dest, dry_run=dry_run, env=env)
        run(["make", "install"], cwd=dest, dry_run=dry_run, env=env)
        mark_done(prefix, "lib-fftw", dry_run, key)
    return (os.path.join(prefix, "include"),
            os.path.join(prefix, "lib", "libfftw3f.dylib"))


def build_modules_macos(prefix, config, jobs, selected, dry_run=False,
                        host=None, env=None):
    """Build the selected C libraries and SoapySDR modules for macOS.

    Generic dependencies (libusb, FFTW) come from Homebrew, which
    build_macos installs; device libraries build from source following
    build_modules_linux, with @loader_path install rpaths where Linux
    uses $ORIGIN. Modules link device libraries by absolute prefix
    paths, which fixup_bundle resolves when the app bundle is packaged.
    Cross-compiles cannot use Homebrew bottles (host-arch only), so they
    build libusb and FFTW from source and link the SDK system curses
    instead of the brew one. A deployment-target floor also forces
    libusb from source: bottles track the runner OS and would break the
    floor check. SoapyAudio needs no backend flags: it uses CoreAudio on
    Apple platforms unconditionally. The SDRplay API comes from a local
    install when usable, else a prefix-local .pkg fetch.
    """
    selected = [key for key in SUPPORTED_MODULES if key in set(selected)]
    sdrplay_inc = sdrplay_lib = ""
    if "sdrplay" in selected:
        sdrplay_inc, sdrplay_lib = sdrplay_api_macos(prefix, dry_run)
    if not selected:
        return
    floor_pinned = env is not None and "MACOSX_DEPLOYMENT_TARGET" in env
    if host is None and not floor_pinned:
        usb_inc, usb_lib = brew_lib_dirs("libusb-1.0/libusb.h",
                                         "libusb-1.0.dylib", "libusb", prefix,
                                         dry_run)
        usb_inc = normalize_libusb_headers(usb_inc, prefix, dry_run)
        env = with_link_path(env, os.path.dirname(usb_lib))
    else:
        usb_inc, usb_lib = build_libusb_macos(prefix, jobs, dry_run, env,
                                              host)
        usb_inc = normalize_libusb_headers(usb_inc, prefix, dry_run)
        env = with_link_path(env, os.path.join(prefix, "lib"))
        pkgdir = os.path.join(prefix, "lib", "pkgconfig")
        existing = (env or {}).get("PKG_CONFIG_PATH", "")
        parts = [pkgdir] + ([existing] if existing else [])
        env = dict(env or {}, PKG_CONFIG_PATH=os.pathsep.join(parts))
    usb_defs = ["-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
                "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    usb_single_defs = ["-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
                       "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib]
    if "hackrf" in selected:
        if host is None:
            fftw_inc, fftw_lib = brew_lib_dirs("fftw3.h", "libfftw3f.dylib",
                                               "fftw", prefix, dry_run)
        else:
            fftw_inc, fftw_lib = build_fftw_macos(prefix, jobs, dry_run,
                                                  env, host)
        # Build only the library: the hackrf-tools sources fail under
        # AppleClang (declaration after a case label in hackrf_debug.c,
        # a warning under gcc), and nothing but libhackrf is needed.
        build_clib_windows(
            "hackrf", "https://github.com/greatscottgadgets/hackrf",
            prefix, config, None, jobs,
            ["-DFFTW_LIBRARIES=%s" % fftw_lib,
             "-DFFTW_INCLUDES=%s" % fftw_inc,
             "-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            subdir="host/libhackrf", dry_run=dry_run, env=env)
    if "rtlsdr" in selected:
        build_clib_windows(
            "librtlsdr", "https://github.com/rtlsdrblog/rtl-sdr-blog",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_defs,
            dry_run=dry_run, env=env)
    if "airspy" in selected:
        build_clib_windows(
            "airspyone_host", "https://github.com/airspy/airspyone_host",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            dry_run=dry_run, env=env)
    if "airspyhf" in selected:
        build_clib_windows(
            "airspyhf", "https://github.com/airspy/airspyhf",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs,
            dry_run=dry_run, env=env)
    if "limesuite" in selected:
        git_clone("https://github.com/myriadrf/LimeSuite",
                  os.path.join(prefix, "src", "LimeSuite"), dry_run)
        patch_limesuite_rpath(os.path.join(prefix, "src", "LimeSuite"),
                              dry_run)
        build_clib_windows(
            "LimeSuite", "https://github.com/myriadrf/LimeSuite",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DCMAKE_INSTALL_RPATH=@loader_path;@loader_path/../../lib",
             "-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON",
             "-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARY:PATH=%s" % usb_lib],
            dry_run=dry_run, env=env)
    if "pluto" in selected:
        build_clib_windows(
            "zstd", "https://github.com/facebook/zstd",
            prefix, config, None, jobs,
            ["-DZSTD_BUILD_PROGRAMS=OFF", "-DZSTD_BUILD_TESTS=OFF"],
            subdir="build/cmake", dry_run=dry_run, env=env)
        build_clib_windows(
            "libxml2", "https://github.com/GNOME/libxml2",
            prefix, config, None, jobs,
            ["-DLIBXML2_WITH_ICONV=OFF", "-DLIBXML2_WITH_ZLIB=OFF",
             "-DLIBXML2_WITH_LZMA=OFF", "-DLIBXML2_WITH_PYTHON=OFF",
             "-DLIBXML2_WITH_PROGRAMS=OFF"],
            dry_run=dry_run, env=env)
        build_clib_windows(
            "libiio", "https://github.com/analogdevicesinc/libiio",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBUSB_INCLUDE_DIR:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DINSTALL_UDEV_RULE=OFF",
             "-DHAVE_DNS_SD=OFF",
             "-DWITH_IIOD=OFF",
             # libiio defaults to a macOS framework + installer package
             # on Darwin, which installs nothing into the prefix.
             "-DOSX_FRAMEWORK=OFF",
             "-DOSX_PACKAGE=OFF"],
            branch="v0.26", dry_run=dry_run, env=env)
        # v0.3 always builds its test/ programs, which include <iio/iio.h>.
        normalize_iio_headers(prefix, dry_run)
        build_clib_windows(
            "libad9361", "https://github.com/analogdevicesinc/libad9361-iio",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix,
             "-DLIBIIO_INCLUDEDIR:PATH=%s" % os.path.join(prefix, "include"),
             "-DLIBIIO_LIBRARIES:PATH=%s" % os.path.join(prefix, "lib",
                                                       "libiio.dylib"),
             "-DBUILD_TESTS=OFF"],
            branch="v0.3", dry_run=dry_run, env=env)
    if "uhd" in selected:
        ensure_mako(dry_run)
        git_clone("https://github.com/EttusResearch/uhd",
                  os.path.join(prefix, "src", "uhd"), dry_run, branch=UHD_TAG)
        build_clib_windows(
            "uhd", "https://github.com/EttusResearch/uhd",
            prefix, config, None, jobs,
            ["-DLIBUSB_INCLUDE_DIRS:PATH=%s" % usb_inc,
             "-DLIBUSB_LIBRARIES:PATH=%s" % usb_lib,
             "-DUHD_IMAGES_DOWNLOAD=ON",
             "-DENABLE_PYTHON_API=OFF", "-DENABLE_EXAMPLES=OFF",
             "-DENABLE_TESTS=OFF"],
            subdir="host", branch=UHD_TAG, dry_run=dry_run, env=env)
    if "bladerf" in selected:
        # bladeRF-power expects Homebrew ncurses at its standard prefix
        # and links a bare -lncurses alongside the FindCurses results.
        # Cross builds cannot use the host-arch bottle, so they rely on
        # FindCurses locating the SDK system curses instead.
        if host is None:
            _, ncurses_lib = brew_lib_dirs("ncurses.h", "libncurses.dylib",
                                           "ncurses", prefix, dry_run)
            bladerf_env = with_link_path(env,
                                         os.path.dirname(ncurses_lib))
        else:
            bladerf_env = env
        bladerf_extra = []
        if host is not None:
            bladerf_extra = ["-DLIBUSB_SKIP_VERSION_CHECK=Yes",
                             "-DLIBUSB_VERSION=%s" % LIBUSB_VERSION]
        build_clib_windows(
            "bladeRF", "https://github.com/Nuand/bladeRF",
            prefix, config, None, jobs,
            ["-DCMAKE_PREFIX_PATH=%s" % prefix] + usb_single_defs +
            ["-DINSTALL_UDEV_RULES=OFF",
             "-DINSTALL_SHELL_COMPLETIONS=OFF",
             "-DTREAT_WARNINGS_AS_ERRORS=OFF"] + bladerf_extra,
            subdir="host", dry_run=dry_run, env=bladerf_env)
    libs = {
        "rtlsdr": (["-DRTLSDR_LIBRARY:PATH=%s" % find_prefix_file(prefix, "librtlsdr.dylib"),
                    "-DRTLSDR_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "rtl-sdr.h", dry_run)]
                   if not dry_run else
                   ["-DRTLSDR_LIBRARY:PATH=%s" % find_prefix_file(
                       prefix, "librtlsdr.dylib", missing="librtlsdr.dylib"),
                    "-DRTLSDR_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "rtl-sdr.h", dry_run)]),
        "airspy": (["-DLIBAIRSPY_LIBRARIES:PATH=%s" % find_prefix_file(prefix, "libairspy.dylib"),
                    "-DLIBAIRSPY_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspy.h", dry_run)]
                   if not dry_run else
                   ["-DLIBAIRSPY_LIBRARIES:PATH=%s" % find_prefix_file(
                       prefix, "libairspy.dylib", missing="libairspy.dylib"),
                    "-DLIBAIRSPY_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspy.h", dry_run)]),
        "airspyhf": (["-DLIBAIRSPYHF_LIBRARIES:PATH=%s" % find_prefix_file(prefix, "libairspyhf.dylib"),
                      "-DLIBAIRSPYHF_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspyhf.h", dry_run)]
                     if not dry_run else
                     ["-DLIBAIRSPYHF_LIBRARIES:PATH=%s" % find_prefix_file(
                         prefix, "libairspyhf.dylib", missing="libairspyhf.dylib"),
                      "-DLIBAIRSPYHF_INCLUDE_DIRS:PATH=%s" % header_dir(prefix, "airspyhf.h", dry_run)]),
        "hackrf": (["-DLIBHACKRF_LIBRARY:PATH=%s" % find_prefix_file(prefix, "libhackrf.dylib"),
                    "-DLIBHACKRF_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "hackrf.h", dry_run)]
                   if not dry_run else
                   ["-DLIBHACKRF_LIBRARY:PATH=%s" % find_prefix_file(
                       prefix, "libhackrf.dylib", missing="libhackrf.dylib"),
                    "-DLIBHACKRF_INCLUDE_DIR:PATH=%s" % header_dir(prefix, "hackrf.h", dry_run)]),
    }
    if "sdrplay" in selected:
        libs["sdrplay"] = ["-DLIBSDRPLAY_INCLUDE_DIRS:PATH=%s" % sdrplay_inc,
                           "-DLIBSDRPLAY_LIBRARIES:PATH=%s" % sdrplay_lib]
    for key in selected:
        if key not in SOAPY_REPOS:
            continue
        soapy_module(SOAPY_NAMES[key], SOAPY_REPOS[key], prefix, config,
                     jobs, None, dry_run, extra=libs.get(key), env=env)
    normalize_macos_load_paths(prefix, dry_run)


def macos_app_rpaths(app):
    """LC_RPATH entries baked into a Mach-O binary, via otool -l."""
    proc = subprocess.run(["otool", "-l", app], capture_output=True,
                          text=True, check=True)
    return re.findall(r"path ([^\s]+) \(offset", proc.stdout)


def verify_macos_bundle_inputs(prefix, dry_run=False):
    """Fail fast before cpack when a bundled binary references a missing lib.

    Replicates fixup_bundle's @rpath search (prefix lib, /usr/local/lib,
    and the app's own rpaths) over the built app and every prefix
    library or module, so a hole in the cached prefix surfaces here with
    the exact file list instead of inside CPack's otool pass.
    """
    if dry_run:
        log("+ verify macOS bundle inputs resolve under %s"
            % os.path.join(prefix, "lib"))
        return
    if platform.system() != "Darwin":
        return
    apps = sorted(glob.glob(os.path.join(ROOT, "build", "macos", "**",
                                        "CubicSDR.app", "Contents", "MacOS",
                                        "CubicSDR"), recursive=True))
    if not apps:
        sys.exit("error: no built CubicSDR.app found; "
                 "cannot verify bundle inputs")
    search = [os.path.join(prefix, "lib"), "/usr/local/lib"]
    for app in apps:
        search += macos_app_rpaths(app)
    missing = {}
    for binary in apps + macos_prefix_binaries(prefix):
        proc = subprocess.run(["otool", "-L", binary], capture_output=True,
                              text=True, check=True)
        for name in re.findall(r"@rpath/(\S+)", proc.stdout):
            if not any(os.path.exists(os.path.join(directory, name))
                       for directory in search):
                missing.setdefault(binary, []).append(name)
    if missing:
        for binary, names in missing.items():
            log("missing @rpath libs for %s: %s"
                % (binary, ", ".join(sorted(set(names)))))
        sys.exit("error: %d bundled binaries reference @rpath libraries "
                 "missing from %s" % (len(missing),
                                       os.path.join(prefix, "lib")))
    log("macOS bundle inputs resolve under %s" % os.path.join(prefix, "lib"))


def sign_macos_binaries(prefix, dry_run=False):
    """Ad-hoc sign the built app and prefix libraries for local runs.

    Apple Silicon refuses to launch unsigned Mach-O images, so sign the
    freshly built app executable plus every prefix dylib and module. The
    packaging pass re-signs the staged bundle after fixup_bundle.
    """
    if dry_run:
        log("+ ad-hoc sign macOS app and prefix libraries")
        return
    if platform.system() != "Darwin":
        return
    apps = sorted(glob.glob(os.path.join(ROOT, "build", "macos", "**",
                                         "CubicSDR.app"),
                             recursive=True))
    members = [os.path.join(app, "Contents", "MacOS", "CubicSDR")
               for app in apps]
    members += macos_prefix_binaries(prefix)
    signed = 0
    for member in members:
        if not os.path.isfile(member):
            continue
        run(["/usr/bin/codesign", "--force", "--sign", "-", member])
        signed += 1
    log("ad-hoc signed %d macOS binaries" % signed)


def otool_deployment_floors(text):
    """Minimum-OS floors from otool -l output.

    Reads minos out of LC_BUILD_VERSION blocks and version out of
    LC_VERSION_MIN_* blocks; anything else shaped like a version
    (notably LC_SOURCE_VERSION) is not a floor and is ignored.
    """
    floors = set()
    cmd = None
    for line in text.splitlines():
        fields = line.strip().split()
        if not fields:
            continue
        if fields[0] == "cmd":
            cmd = fields[1] if len(fields) > 1 else None
        elif fields[0] == "minos" and cmd == "LC_BUILD_VERSION":
            floors.add(fields[1])
        elif fields[0] == "version" and cmd in (
                "LC_VERSION_MIN_MACOSX", "LC_VERSION_MIN_IPHONEOS",
                "LC_VERSION_MIN_TVOS", "LC_VERSION_MIN_WATCHOS"):
            floors.add(fields[1])
    return floors


def staged_macos_apps():
    """Staged app bundles from the DragNDrop cpack pass."""
    return sorted(glob.glob(os.path.join(ROOT, "build", "macos",
                                         "_CPack_Packages", "Darwin",
                                         "DragNDrop", "*", "CubicSDR.app")))


def verify_macos_codesign(dry_run=False):
    """Fail when the staged bundle signature does not verify.

    Ad-hoc or paid, an invalid signature is killed on launch, so
    verify --strict over the staged app (the bytes the DMG ships)
    and fail the packaging build instead of publishing a bundle
    macOS will refuse to run.
    """
    if dry_run:
        log("+ verify staged macOS bundle signature")
        return
    if platform.system() != "Darwin":
        return
    apps = staged_macos_apps()
    if not apps:
        sys.exit("error: no staged CubicSDR.app found; "
                 "cannot verify code signature")
    for app in apps:
        proc = subprocess.run(["/usr/bin/codesign", "--verify", "--deep",
                               "--strict", app],
                              capture_output=True, text=True)
        if proc.returncode != 0:
            if proc.stderr.strip():
                log(proc.stderr.strip())
            sys.exit("error: staged %s signature invalid" % app)
    log("staged macOS bundle signature verifies")


def verify_macos_deployment_floor(min_version, dry_run=False):
    """Fail when a staged bundle binary targets newer macOS.

    Runs after cpack over the staged DragNDrop tree (the pre-package app
    has no bundled frameworks or modules yet; fixup_bundle stages them
    at packaging time). Reads the minos (or version) load command of the
    staged app and every bundled framework and module; anything above
    min_version would load on the build runner but refuse to launch on
    the older release the bundle targets.
    """
    if dry_run:
        log("+ verify staged macOS bundle targets macOS %s" % min_version)
        return
    if platform.system() != "Darwin":
        return
    apps = staged_macos_apps()
    if not apps:
        sys.exit("error: no staged CubicSDR.app found; "
                 "cannot verify deployment target")
    offenders = {}
    for app in apps:
        members = [os.path.join(app, "Contents", "MacOS", "CubicSDR")]
        members += sorted(glob.glob(os.path.join(app, "Contents", "Frameworks",
                                                 "*.dylib")))
        members += sorted(glob.glob(os.path.join(app, "Contents", "MacOS",
                                                 "modules", "*.so")))
        for member in members:
            if not os.path.isfile(member):
                continue
            proc = subprocess.run(["otool", "-l", member], capture_output=True,
                                  text=True, check=True)
            floors = otool_deployment_floors(proc.stdout)
            for floor in sorted(floors):
                if floor != min_version:
                    offenders.setdefault(member, []).append(floor)
    if offenders:
        for member, floors in sorted(offenders.items()):
            log("%s targets macOS %s (want %s)"
                % (member, ", ".join(floors), min_version))
        sys.exit("error: %d staged binaries sit above the macOS %s floor"
                 % (len(offenders), min_version))
    log("staged macOS bundle targets macOS %s" % min_version)


def macos_prefix_binaries(prefix):
    """Every prefix Mach-O binary that can enter the macOS bundle.

    Modules reference device libraries by absolute build-tree paths, and
    fixup_bundle analyzes the whole closure, so transitive @rpath
    references in installed and build-tree libraries matter as much as
    the modules' own.
    """
    patterns = [os.path.join(prefix, "lib", "*.dylib"),
                os.path.join(prefix, "build", "**", "*.dylib"),
                os.path.join(prefix, "lib", "SoapySDR", "modules*", "*.so")]
    seen = set()
    binaries = []
    for pattern in patterns:
        for path in sorted(glob.glob(pattern, recursive=True)):
            real = os.path.realpath(path)
            if real not in seen and os.path.isfile(real):
                seen.add(real)
                binaries.append(path)
    return binaries


def normalize_macos_load_paths(prefix, dry_run=False):
    """Rewrite @rpath load commands in prefix binaries to absolute paths.

    fixup_bundle resolves absolute install names directly, while its
    cached @rpath lookups can miss files that plain find_file locates in
    the same install script. Covers modules and the device libraries they
    pull in transitively.
    """
    if dry_run:
        log("+ rewrite @rpath load commands in macOS prefix libraries")
        return
    if platform.system() != "Darwin":
        return
    require("install_name_tool", dry_run)
    libdir = os.path.join(prefix, "lib")
    for binary in macos_prefix_binaries(prefix):
        proc = subprocess.run(["otool", "-L", binary], capture_output=True,
                              text=True, check=True)
        refs = re.findall(r"@rpath/\S+", "\n".join(
            proc.stdout.splitlines()[1:]))
        for ref in sorted(set(refs)):
            target = os.path.join(libdir, os.path.basename(ref))
            if not os.path.exists(target):
                sys.exit("error: %s references %s, missing from %s"
                         % (binary, ref, libdir))
            run(["install_name_tool", "-change", ref, target, binary])


def log_dmg_forensics(pkgdir):
    """Dump dmg staging state after a DragNDrop failure; best effort only.

    hdiutil convert has reported a corrupt temp.dmg while create exited 0,
    so record sizes, free space, and image validity for the failure log.
    Never raises.
    """
    temp_image = os.path.join(pkgdir, "temp.dmg")
    probes = [["ls", "-lh", temp_image],
              ["du", "-sh", pkgdir],
              ["df", "-h"],
              ["hdiutil", "imageinfo", temp_image]]
    if os.path.exists(temp_image):
        probes.append(["hdiutil", "verify", temp_image])
    for cmd in probes:
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True)
        except OSError as exc:
            log("dmg forensics: cannot run %s: %s" % (" ".join(cmd), exc))
            continue
        log("+ %s (exit %d)" % (" ".join(cmd), proc.returncode))
        for line in ((proc.stdout or "") + (proc.stderr or "")).splitlines():
            log("  " + line)


def run_dmg_package(build_dir, dry_run=False):
    """Run the DragNDrop cpack pass, retrying once after forensics on failure.

    The retry separates transient hdiutil flakes from geometry-gated
    corrupt-image failures; it raises if the second attempt also fails.
    """
    cmd = ["cpack", "-G", "DragNDrop"]
    try:
        run(cmd, cwd=build_dir, dry_run=dry_run)
    except subprocess.CalledProcessError:
        log_dmg_forensics(os.path.join(
            build_dir, "_CPack_Packages", "Darwin", "DragNDrop"))
        run(cmd, cwd=build_dir, dry_run=dry_run)


def build_macos(args, dry_run=False):
    """Full macOS build: Homebrew deps, source liquid/Soapy, modules, app."""
    # brew comes first; cmake arrives via brew, so it is required later.
    for prog in ["brew", "git", "make"]:
        require(prog, dry_run)
    prefix = os.path.abspath(args.deps_prefix or default_prefix())
    arch_env, host = macos_build_flags(args.macos_arch, args.macos_min_version)
    ensure_macos_prefix_flavor(prefix, arch_env.get("CMAKE_OSX_ARCHITECTURES"),
                               host, args.macos_min_version, args.skip_deps,
                               dry_run)
    if not args.skip_deps:
        run(["brew", "install", "automake", "cmake", "git", "autoconf",
             "libtool", "pkg-config", "wget", "libusb", "fftw", "hamlib",
             "ncurses"],
            dry_run=dry_run)
        require("cmake", dry_run)
        build_liquid(prefix, args.jobs, dry_run, arch_env, host=host)
        build_libwsjtx(prefix, args.config, args.jobs, dry_run=dry_run,
                        env=arch_env)
        build_soapy(prefix, args.config, args.jobs, dry_run=dry_run,
                    env=arch_env, host=host)
        build_modules_macos(prefix, args.config, args.jobs,
                            selected_modules(args.modules), dry_run,
                            host=host, env=arch_env)
    else:
        require("cmake", dry_run)
    normalize_liquid_macos(prefix, dry_run)
    soapy_cmake = find_soapysdr_cmake(prefix, dry_run)
    app_env = {"CUBICSDR_MACOS_PREFIX": prefix,
               "CUBICSDR_SOAPY_CMAKE": soapy_cmake,
               "CMAKE_PREFIX_PATH": prefix}
    app_env.update(arch_env)
    run_configure(os.path.join(ROOT, "build", "macos"),
                  ["cmake", "--preset", "macos",
                   "-DCMAKE_BUILD_TYPE=%s" % args.config]
                  + digital_lab_flag(args),
                  dry_run, env=app_env)
    run(["cmake", "--build", "--preset", "macos", "-j", str(args.jobs)],
        dry_run=dry_run, env=arch_env)
    sign_macos_binaries(prefix, dry_run)
    if args.package == "dmg":
        verify_macos_bundle_inputs(prefix, dry_run)
        run_dmg_package(os.path.join(ROOT, "build", "macos"), dry_run)
        verify_macos_codesign(dry_run)
        if args.macos_min_version is not None:
            verify_macos_deployment_floor(args.macos_min_version, dry_run)


def build_appimage(args, dry_run=False):
    """Build the Linux app, then bundle an AppDir and run linuxdeploy.

    Built with the linux-appimage preset so the app scans exe-relative
    modules/. Prefix libraries are staged into the AppDir and exported
    on LD_LIBRARY_PATH so from-source deps (SoapySDR, liquid-dsp)
    resolve during linuxdeploy's dependency pass.
    """
    require("cmake", dry_run)
    prefix = os.path.abspath(args.deps_prefix or default_prefix())
    preset = "linux-appimage"
    if not args.skip_deps:
        build_linux(args, dry_run, preset=preset)
    # Preset binary dirs are build/<preset name>; the appimage build never
    # shares the plain linux build tree.
    build_dir = os.path.join(ROOT, "build", preset)
    appdir = os.path.join(ROOT, "build", "AppDir")
    if not dry_run and os.path.isdir(appdir):
        shutil.rmtree(appdir)
    log("installing to %s" % appdir if not dry_run else "would install to %s" % appdir)
    if not dry_run:
        os.makedirs(os.path.join(appdir, "usr"), exist_ok=True)
    run(["cmake", "--install", build_dir,
         "--prefix", os.path.join(appdir, "usr")], dry_run=dry_run)
    # The desktop template carries an absolute Icon path for normal
    # installs; linuxdeploy needs the bare icon name matching --icon-file.
    staged_desktop = os.path.join(appdir, "usr", "share", "applications",
                                  "CubicSDR.desktop")
    if dry_run:
        log("+ point staged desktop file Icon at the bundled icon")
    else:
        with open(staged_desktop) as handle:
            desktop = handle.read()
        desktop = re.sub(r"(?m)^Icon=.*$", "Icon=CubicSDR", desktop)
        with open(staged_desktop, "w", newline="") as handle:
            handle.write(desktop)
    if dry_run:
        log("+ stage prefix libraries into %s"
            % os.path.join(appdir, "usr", "lib"))
        log("+ stage SoapySDR modules into %s"
            % os.path.join(appdir, "usr", "bin", "modules"))
        log("+ stage SDRplay API notice into %s"
            % os.path.join(appdir, "usr", "share", "doc", "cubicsdr"))
    else:
        libdir = os.path.join(appdir, "usr", "lib")
        os.makedirs(libdir, exist_ok=True)
        for lib in glob.glob(os.path.join(prefix, "lib", "*.so*")):
            if os.path.isfile(lib):
                shutil.copy(lib, libdir)
        # SoapyAudio links system audio libraries that linuxdeploy cannot
        # see (dlopened module); stage them so the module always loads.
        for pattern in ("libasound.so*", "libjack.so*"):
            for sysdir in ("/usr/lib/x86_64-linux-gnu",
                           "/usr/lib/aarch64-linux-gnu", "/usr/lib"):
                for syslib in glob.glob(os.path.join(sysdir, pattern)):
                    if os.path.isfile(syslib):
                        shutil.copy(syslib, libdir)
        # Exe-relative modules/ is what the bundled-mods build scans.
        moddir = os.path.join(appdir, "usr", "bin", "modules")
        os.makedirs(moddir, exist_ok=True)
        for mods in glob.glob(os.path.join(prefix, "lib", "SoapySDR", "modules*")):
            for mod in glob.glob(os.path.join(mods, "*.so")):
                shutil.copy(mod, moddir)
        # License compliance: the SDRplay notice ships wherever its
        # library does.
        if first_glob([os.path.join(prefix, "lib", "SoapySDR", "modules*",
                                    "libsdrPlay*")]):
            docdir = os.path.join(appdir, "usr", "share", "doc", "cubicsdr")
            os.makedirs(docdir, exist_ok=True)
            shutil.copy(os.path.join(ROOT, "docs", "SDRplay-API-NOTICE.txt"),
                        docdir)
    tool = os.path.join(prefix, linuxdeploy_asset())
    if not os.path.exists(tool):
        download(LINUXDEPLOY_RELEASE + "/" + linuxdeploy_asset(), tool,
                 dry_run)
    if not dry_run:
        os.chmod(tool, 0o755)
    run([tool, "--appimage-extract-and-run", "--appdir", appdir,
         "--desktop-file", os.path.join(build_dir, "CubicSDR.desktop"),
         "--icon-file", os.path.join(ROOT, "src", "CubicSDR.png"),
         "--output", "appimage"], cwd=os.path.join(ROOT, "build"), dry_run=dry_run,
        env={"APPIMAGE_EXTRACT_AND_RUN": "1",
             "LD_LIBRARY_PATH": os.path.join(prefix, "lib")})


def build_spike(args, target, dry_run=False):
    """Configure and build one experiment under spike/ (standalone project)."""
    src = os.path.join(ROOT, "spike")
    main_file = os.path.join(src, "%s_spike.cpp" % args.spike)
    if not os.path.isfile(main_file):
        sys.exit("error: unknown spike '%s' (no %s)" % (args.spike, main_file))
    for prog in ["cmake", "git"]:
        require(prog, dry_run)
    build = os.path.join(ROOT, "build", "spike")
    cmd = ["cmake", "-S", src, "-B", build]
    cmd += ["-DBGFXSPIKE_PREBUILT_SHADERS=%s" % ("ON" if args.shaders == "prebuilt" else "OFF")]
    if target == "windows":
        cmd += ["-G", vs_generator(), "-A", args.arch]
    else:
        cmd += ["-DCMAKE_BUILD_TYPE=%s" % args.config]
    run(cmd, dry_run=dry_run)
    cmd = ["cmake", "--build", build, "--target", "%s_spike" % args.spike]
    if target == "windows":
        cmd += ["--config", args.config, "--parallel", str(args.jobs)]
        exe = os.path.join(build, args.config, "%s_spike.exe" % args.spike)
    else:
        cmd += ["-j", str(args.jobs)]
        exe = os.path.join(build, "%s_spike" % args.spike)
    run(cmd, dry_run=dry_run)
    log("spike binary: %s" % exe)


def clean(target, dry_run=False):
    """Remove the whole build tree, including the dependency prefix."""
    path = os.path.join(ROOT, "build")
    log("would remove %s" % path if dry_run else "removing %s" % path)
    if not dry_run and os.path.isdir(path):
        _rmtree(path)


def main(argv=None):
    """Parse args, validate the platform/package pairing, and dispatch."""
    args = parse_args(argv or sys.argv[1:])
    target = args.platform
    if target == "auto":
        target = {"Windows": "windows", "Linux": "linux",
                  "Darwin": "macos"}.get(platform.system())
        if target is None:
            sys.exit("error: unsupported host; pass --platform explicitly")
    if args.macos_arch != "native" and target != "macos":
        sys.exit("error: --macos-arch is macOS-only")
    if args.macos_min_version is not None and target != "macos":
        sys.exit("error: --macos-min-version is macOS-only")
    if args.vs_version != 18 and target != "windows":
        sys.exit("error: --vs-version is Windows-only")
    global VS_VERSION
    VS_VERSION = args.vs_version
    if target == "windows":
        prefer_vs_cmake()
    # Pinned third-party sources predate CMake 4 support; allow their
    # old minimums instead of failing the configure.
    os.environ.setdefault("CMAKE_POLICY_VERSION_MINIMUM", "3.5")
    pairs = {"deb": "linux", "nsis": "windows", "dmg": "macos", "appimage": "linux"}
    if args.package != "none" and pairs[args.package] != target:
        sys.exit("error: --package %s needs --platform %s"
                 % (args.package, pairs[args.package]))
    if args.clean:
        clean(target, args.dry_run)
        return 0
    if args.spike:
        build_spike(args, target, args.dry_run)
        log("done")
        return 0
    log("building CubicSDR for %s (%s)" % (target, args.config))
    if target == "windows":
        build_windows(args, args.dry_run)
    elif target == "linux":
        if args.package == "appimage":
            build_appimage(args, args.dry_run)
        else:
            build_linux(args, args.dry_run)
    elif target == "macos":
        build_macos(args, args.dry_run)
    if args.run_tests:
        build_tests(args, target, args.dry_run)
    log("done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
