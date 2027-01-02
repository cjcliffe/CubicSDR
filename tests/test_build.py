# Copyright (c) Charles J. Cliffe
# SPDX-License-Identifier: GPL-2.0+
"""Regression tests for build.py's dependency and module planning.

These run anywhere with a stock Python 3: they exercise pure planning
helpers and filesystem helpers against temporary directories, never the
network or a compiler. Run with: python -m unittest discover -s tests
"""
import io
import os
import platform
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import build


class SelectedModulesTests(unittest.TestCase):
    def test_default_excludes_opt_outs(self):
        selected = build.selected_modules("default")
        self.assertIn("rtlsdr", selected)
        self.assertIn("audio", selected)
        self.assertNotIn("netsdr", selected)
        self.assertNotIn("uhd", selected)

    def test_all_includes_everything(self):
        self.assertEqual(set(build.selected_modules("all")),
                         set(build.SUPPORTED_MODULES))

    def test_none_is_empty(self):
        self.assertEqual(build.selected_modules("none"), [])

    def test_unknown_module_fails(self):
        with self.assertRaises(SystemExit):
            build.selected_modules("nope")


class MacosBuildFlagsTests(unittest.TestCase):
    def test_native_has_no_host(self):
        _, host = build.macos_build_flags("native")
        self.assertIsNone(host)

    def test_arch_is_always_pinned(self):
        for spec in ("native", "x86_64", "arm64"):
            env, _ = build.macos_build_flags(spec)
            self.assertTrue(env["CMAKE_OSX_ARCHITECTURES"])

    def test_cross_adds_arch_flags_and_host(self):
        # Exercise whichever arch is not native here so the cross path
        # runs on any machine.
        native = platform.machine().replace("aarch64", "arm64")
        target = "x86_64" if native != "x86_64" else "arm64"
        env, host = build.macos_build_flags(target)
        self.assertEqual(host, "%s-apple-darwin" % target)
        for var in ("CFLAGS", "CXXFLAGS", "OBJCFLAGS", "OBJCXXFLAGS",
                    "LDFLAGS"):
            self.assertIn("-arch %s" % target, env[var])

    def test_default_leaves_deployment_target_alone(self):
        for spec in ("native", "x86_64", "arm64"):
            env, _ = build.macos_build_flags(spec)
            self.assertNotIn("MACOSX_DEPLOYMENT_TARGET", env)
            for var in ("CFLAGS", "CXXFLAGS", "OBJCFLAGS", "OBJCXXFLAGS",
                        "LDFLAGS"):
                self.assertNotIn("mmacosx-version-min",
                                 env.get(var, ""))

    def test_min_version_pins_deployment_target(self):
        native = platform.machine().replace("aarch64", "arm64")
        target = "x86_64" if native != "x86_64" else "arm64"
        for spec in ("native", target):
            env, host = build.macos_build_flags(spec, "11.0")
            self.assertEqual(env["MACOSX_DEPLOYMENT_TARGET"], "11.0")
            for var in ("CFLAGS", "CXXFLAGS", "OBJCFLAGS", "OBJCXXFLAGS",
                        "LDFLAGS"):
                self.assertIn("-mmacosx-version-min=11.0", env[var])
        env, host = build.macos_build_flags(target, "11.0")
        self.assertEqual(host, "%s-apple-darwin" % target)
        self.assertIn("-arch %s" % target, env["CFLAGS"])
        _, native_host = build.macos_build_flags("native", "11.0")
        self.assertIsNone(native_host)


class NormalizeLiquidMacosTests(unittest.TestCase):
    def test_renames_archive_and_drops_shared(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            for name in ("libliquid.ar", "libliquid.dylib",
                         "libliquid.1.dylib", "libother.dylib"):
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            build.normalize_liquid_macos(prefix)
            remaining = sorted(os.listdir(lib))
        self.assertEqual(remaining, ["libliquid.a", "libother.dylib"])

    def test_dry_run_changes_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            before = ["libliquid.ar", "libliquid.dylib"]
            for name in before:
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            build.normalize_liquid_macos(prefix, dry_run=True)
            self.assertEqual(sorted(os.listdir(lib)), sorted(before))


class NormalizeLiquidLinuxTests(unittest.TestCase):
    def test_drops_shared_keeps_archive(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            for name in ("libliquid.a", "libliquid.so",
                         "libliquid.so.1", "libliquid.so.1.8.3",
                         "libother.so"):
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            build.normalize_liquid_linux(prefix)
            remaining = sorted(os.listdir(lib))
        self.assertEqual(remaining, ["libliquid.a", "libother.so"])

    def test_dry_run_changes_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            before = ["libliquid.a", "libliquid.so.1"]
            for name in before:
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            build.normalize_liquid_linux(prefix, dry_run=True)
            self.assertEqual(sorted(os.listdir(lib)), sorted(before))


class SystemLibdecorTests(unittest.TestCase):
    def test_missing_pkg_config_is_not_found(self):
        from unittest import mock
        with mock.patch.object(build.shutil, "which", return_value=None):
            self.assertFalse(build.system_libdecor_found())

    def test_pkg_config_failure_is_not_found(self):
        import subprocess
        from unittest import mock
        with mock.patch.object(build.shutil, "which",
                               return_value="/usr/bin/pkg-config"), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=subprocess.CompletedProcess(
                                      [], 1, "", "")):
            self.assertFalse(build.system_libdecor_found())

    def test_pkg_config_success_is_found(self):
        import subprocess
        from unittest import mock
        with mock.patch.object(build.shutil, "which",
                               return_value="/usr/bin/pkg-config"), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=subprocess.CompletedProcess(
                                      [], 0, "", "")):
            self.assertTrue(build.system_libdecor_found())


class SystemWaylandTests(unittest.TestCase):
    def test_missing_pkg_config_is_not_found(self):
        from unittest import mock
        with mock.patch.object(build.shutil, "which", return_value=None):
            self.assertFalse(build.system_wayland_found())

    def test_pkg_config_failure_is_not_found(self):
        import subprocess
        from unittest import mock
        with mock.patch.object(build.shutil, "which",
                               return_value="/usr/bin/pkg-config"), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=subprocess.CompletedProcess(
                                      [], 1, "", "")):
            self.assertFalse(build.system_wayland_found())

    def test_pkg_config_success_is_found(self):
        import subprocess
        from unittest import mock
        with mock.patch.object(build.shutil, "which",
                               return_value="/usr/bin/pkg-config"), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=subprocess.CompletedProcess(
                                      [], 0, "", "")):
            self.assertTrue(build.system_wayland_found())


class LinuxSystemLibraryTests(unittest.TestCase):
    def check(self, builder, header, library):
        from unittest import mock
        with mock.patch.object(build.os.path, "isfile",
                               side_effect=lambda path: path == header), \
                mock.patch.object(build.glob, "glob",
                                  side_effect=lambda path:
                                  [path] if path == library else []):
            result = builder("/prefix", 2, False, dry_run=True)
        self.assertEqual(result, ("/usr/include", library))

    def test_system_libusb_is_used(self):
        self.check(build.build_libusb_linux,
                   "/usr/include/libusb-1.0/libusb.h",
                   "/usr/lib/libusb-1.0.so")

    def test_system_fftw_is_used(self):
        self.check(build.build_fftw_linux, "/usr/include/fftw3.h",
                   "/usr/lib/x86_64-linux-gnu/libfftw3f.so")


class PortableBinaryTests(unittest.TestCase):
    """Build-host CPU features must not leak into packaged binaries."""

    def dry_run_output(self, func, *args, **kwargs):
        buf = io.StringIO()
        with redirect_stdout(buf):
            func(*args, dry_run=True, **kwargs)
        return buf.getvalue()

    def test_liquid_ignores_host_avx(self):
        with tempfile.TemporaryDirectory() as prefix:
            out = self.dry_run_output(build.build_liquid, prefix, 2)
        for ext in ("avx", "avx2", "avx512f"):
            self.assertIn("ax_cv_have_%s_ext=no" % ext, out)

    def test_linux_limesuite_disables_native_simd(self):
        with tempfile.TemporaryDirectory() as prefix:
            out = self.dry_run_output(build.build_modules_linux, prefix,
                                      "Release", 2, ["limesuite"], True)
        self.assertIn("-DENABLE_SIMD_FLAGS=none", out)


class BuildWsjtxTests(unittest.TestCase):
    def dry_run_output(self, func, *args, **kwargs):
        buf = io.StringIO()
        with redirect_stdout(buf):
            func(*args, dry_run=True, **kwargs)
        return buf.getvalue()

    def test_pinned_tag_and_no_tests(self):
        with tempfile.TemporaryDirectory() as prefix:
            out = self.dry_run_output(build.build_libwsjtx, prefix,
                                      "Release", 2)
        self.assertIn("-b %s" % build.WSJTX_TAG, out)
        self.assertIn("-DWSJTX_BUILD_TESTS=OFF", out)
        self.assertIn("-DCMAKE_INSTALL_LIBDIR=lib", out)
        self.assertIn("-DBUILD_SHARED_LIBS=ON", out)


class LinuxdeployAssetTests(unittest.TestCase):
    def test_x86_64_asset(self):
        self.assertEqual(build.linuxdeploy_asset("x86_64"),
                         "linuxdeploy-x86_64.AppImage")

    def test_aarch64_variants(self):
        for machine in ("aarch64", "arm64", "ARM64"):
            self.assertEqual(build.linuxdeploy_asset(machine),
                             "linuxdeploy-aarch64.AppImage")

    def test_arm32_is_armhf(self):
        self.assertEqual(build.linuxdeploy_asset("armv7l"),
                         "linuxdeploy-armhf.AppImage")

    def test_unknown_defaults_to_x86_64(self):
        self.assertEqual(build.linuxdeploy_asset("riscv64"),
                         "linuxdeploy-x86_64.AppImage")


class MacosModulesDryRunTests(unittest.TestCase):
    def test_default_modules_plan_runs(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.build_modules_macos(
                prefix, "Release", 2,
                build.selected_modules("default"), dry_run=True)

    def test_sdrplay_fetch_is_planned(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_modules_macos(
                    prefix, "Release", 2, ["sdrplay", "audio"], dry_run=True)
            out = buf.getvalue()
            self.assertIn("hardware-api-macos", out)
            self.assertIn("-DLIBSDRPLAY_INCLUDE_DIRS", out)
            self.assertIn("-DLIBSDRPLAY_LIBRARIES", out)

    def test_darwin_modules_carry_prefix_rpath(self):
        from unittest import mock
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                buf = io.StringIO()
                with redirect_stdout(buf):
                    build.soapy_module(
                        "SoapyAudio",
                        "https://github.com/pothosware/SoapyAudio",
                        prefix, "Release", 2, None, True)
                self.assertIn("-DCMAKE_INSTALL_RPATH=", buf.getvalue())
                self.assertIn(os.path.join(prefix, "lib"), buf.getvalue())

    def test_libiio_disables_osx_framework(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_modules_macos(
                    prefix, "Release", 2, ["pluto"], dry_run=True)
            self.assertIn("-DOSX_FRAMEWORK=OFF", buf.getvalue())
            self.assertIn("-DOSX_PACKAGE=OFF", buf.getvalue())

    def test_cross_build_uses_source_deps(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_modules_macos(
                    prefix, "Release", 2,
                    ["rtlsdr", "hackrf", "bladerf", "pluto"],
                    dry_run=True, host="x86_64-apple-darwin",
                    env={"CMAKE_OSX_ARCHITECTURES": "x86_64"})
            out = buf.getvalue()
            self.assertIn("--host=x86_64-apple-darwin", out)
            self.assertIn("libusb-1.0.27.tar.bz2", out)
            self.assertIn("fftw-", out)
            self.assertIn("-DLIBUSB_SKIP_VERSION_CHECK=Yes", out)
            self.assertIn("-DLIBUSB_VERSION=1.0.27", out)
            self.assertIn("-b v0.3", out)
            self.assertLess(out.index("normalize libiio"),
                            out.index("libad9361"))
            self.assertNotIn("Cellar", out)
            self.assertIn("+ rewrite @rpath load commands in macOS "
                          "prefix libraries", out)

    def test_pinned_native_build_uses_source_libusb(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_modules_macos(
                    prefix, "Release", 2, ["rtlsdr"],
                    dry_run=True, host=None,
                    env={"CMAKE_OSX_ARCHITECTURES": "arm64",
                         "MACOSX_DEPLOYMENT_TARGET": "11.0"})
            self.assertIn("libusb-1.0.27.tar.bz2", buf.getvalue())

    def test_unpinned_native_build_uses_brew_libusb(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_modules_macos(
                    prefix, "Release", 2, ["rtlsdr"],
                    dry_run=True, host=None,
                    env={"CMAKE_OSX_ARCHITECTURES": "arm64"})
            self.assertNotIn("libusb-1.0.27.tar.bz2", buf.getvalue())

    def test_full_macos_plan_both_arches(self):
        for extra in ([], ["--macos-arch", "x86_64"]):
            with tempfile.TemporaryDirectory() as prefix:
                args = (["--platform", "macos", "--modules", "default",
                         "--package", "dmg", "--deps-prefix", prefix,
                         "--dry-run"] + extra)
                self.assertEqual(build.main(args), 0)

    def test_macos_arch_rejected_off_macos(self):
        with self.assertRaises(SystemExit):
            build.main(["--platform", "linux", "--macos-arch", "x86_64",
                        "--dry-run"])

    def test_macos_min_version_rejected_off_macos(self):
        with self.assertRaises(SystemExit):
            build.main(["--platform", "linux", "--macos-min-version", "11.0",
                        "--dry-run"])

    def test_min_version_plan_dry_runs(self):
        with tempfile.TemporaryDirectory() as prefix:
            args = ["--platform", "macos", "--modules", "default",
                    "--package", "dmg", "--deps-prefix", prefix,
                    "--macos-arch", "x86_64", "--macos-min-version", "11.0",
                    "--dry-run"]
            self.assertEqual(build.main(args), 0)


class SdrplayFetchTests(unittest.TestCase):
    def test_windows_fetch_dry_run_plans_download(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            buf = io.StringIO()
            with redirect_stdout(buf):
                inc, lib, dll = build.fetch_sdrplay_api_windows(
                    prefix, "x64", dry_run=True)
            out = buf.getvalue()
            self.assertIn("hardware-api-windows", out)
            self.assertIn("innoextract", out)
            self.assertTrue(inc.endswith(os.path.join("app", "API", "inc")))
            self.assertTrue(lib.endswith("sdrplay_api.lib"))
            self.assertTrue(dll.endswith("sdrplay_api.dll"))
            self.assertEqual(os.listdir(prefix), [])

    def test_windows_prefers_local_install(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            fake = os.path.join(prefix, "API")
            with mock.patch.object(build, "find_sdrplay_api",
                                   return_value=fake) as finder, \
                    mock.patch.object(build, "download") as dl:
                inc, lib, dll = build.sdrplay_api_windows(
                    prefix, "x64", dry_run=True)
            finder.assert_called_once()
            dl.assert_not_called()
            self.assertEqual(inc, os.path.join(fake, "inc"))
            self.assertEqual(lib, os.path.join(fake, "x64", "sdrplay_api.lib"))
            self.assertEqual(dll, os.path.join(fake, "x64", "sdrplay_api.dll"))

    def test_linux_fetch_lays_out_prefix(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            unpack = os.path.join(prefix, "src",
                                  "sdrplay-api-%s" % build.SDRPLAY_API_VERSION)
            os.makedirs(os.path.join(unpack, "inc"))
            for subdir in ("amd64", "arm64", "armhf"):
                os.makedirs(os.path.join(unpack, subdir))
                with open(os.path.join(
                        unpack, subdir,
                        "libsdrplay_api.so.%s" % build.SDRPLAY_API_VERSION),
                        "w") as handle:
                    handle.write("x")
            with open(os.path.join(unpack, "inc", "sdrplay_api.h"),
                      "w") as handle:
                handle.write("x")
            with mock.patch.object(build, "download") as dl, \
                    mock.patch.object(build, "run") as rn, \
                    mock.patch.object(build.os, "symlink") as ln:
                inc, lib = build.fetch_sdrplay_api_linux(
                    prefix, dry_run=False)
            dl.assert_called_once()
            self.assertIn("hardware-api-linux", dl.call_args[0][0])
            rn.assert_called_once()
            self.assertIn("--noexec", rn.call_args[0][0])
            self.assertTrue(os.path.isfile(
                os.path.join(prefix, "include", "sdrplay_api.h")))
            self.assertTrue(os.path.isfile(os.path.join(
                prefix, "lib",
                "libsdrplay_api.so.%s" % build.SDRPLAY_API_VERSION)))
            self.assertEqual(ln.call_count, 2)
            self.assertEqual(lib, os.path.join(prefix, "lib",
                                               "libsdrplay_api.so"))

    def test_linux_fetch_skips_when_stamped(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "sdrplay-api", dry_run=False,
                            key=build.SDRPLAY_API_VERSION)
            with mock.patch.object(build, "download") as dl, \
                    mock.patch.object(build, "run") as rn:
                build.fetch_sdrplay_api_linux(prefix, dry_run=False)
            dl.assert_not_called()
            rn.assert_not_called()

    def test_macos_fetch_links_soname(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            unpack = os.path.join(prefix, "src",
                                  "sdrplay-api-%s" % build.SDRPLAY_API_VERSION)
            os.makedirs(unpack)
            with open(os.path.join(unpack, "Payload"), "w") as handle:
                handle.write("x")
            payload_lib = os.path.join(unpack + "-payload", "Library",
                                       "SDRplayAPI", "3.15.1", "lib")
            payload_inc = os.path.join(unpack + "-payload", "Library",
                                       "SDRplayAPI", "3.15.1", "include")
            os.makedirs(payload_lib)
            os.makedirs(payload_inc)
            with open(os.path.join(payload_lib, "libsdrplay_api.so.3.15"),
                      "w") as handle:
                handle.write("x")
            with open(os.path.join(payload_inc, "sdrplay_api.h"),
                      "w") as handle:
                handle.write("x")
            with mock.patch.object(build, "download") as dl, \
                    mock.patch.object(build, "run") as rn, \
                    mock.patch.object(build, "require"), \
                    mock.patch.object(build.os, "symlink") as ln:
                inc, lib = build.fetch_sdrplay_api_macos(
                    prefix, dry_run=False)
            dl.assert_called_once()
            self.assertIn("hardware-api-macos", dl.call_args[0][0])
            self.assertEqual(rn.call_count, 2)
            self.assertIn("pkgutil", rn.call_args_list[0][0][0])
            self.assertIn("tar", rn.call_args_list[1][0][0])
            self.assertTrue(os.path.isfile(os.path.join(
                prefix, "lib", "libsdrplay_api.so.3.15")))
            self.assertTrue(os.path.isfile(
                os.path.join(prefix, "include", "sdrplay_api.h")))
            ln.assert_called_once_with(
                "libsdrplay_api.so.3.15",
                os.path.join(prefix, "lib", "libsdrplay_api.so.3"))


class MacosStampPartsTests(unittest.TestCase):
    def test_none_off_mac(self):
        self.assertIsNone(build.macos_stamp_parts(None))
        self.assertIsNone(build.macos_stamp_parts({}))
        self.assertIsNone(build.macos_stamp_parts({"CFLAGS": "-O2"}))

    def test_covers_arch_host_and_floor(self):
        # Exercise whichever arch is not native here so the cross path
        # (and its host triplet) is asserted on any machine.
        native = platform.machine().replace("aarch64", "arm64")
        target = "x86_64" if native != "x86_64" else "arm64"
        env, host = build.macos_build_flags(target, "11.0")
        parts = build.macos_stamp_parts(env, host)
        self.assertEqual(parts[0], target)
        self.assertEqual(parts[1], "%s-apple-darwin" % target)
        self.assertEqual(parts[2], "11.0")

    def test_native_stamp_has_no_host(self):
        env, host = build.macos_build_flags("native", "11.0")
        parts = build.macos_stamp_parts(env, host)
        self.assertEqual(parts[0], platform.machine().replace("aarch64", "arm64"))
        self.assertIsNone(parts[1])
        self.assertEqual(parts[2], "11.0")

    def test_floor_change_rekeys(self):
        env, host = build.macos_build_flags("x86_64")
        modern = build.stamp_key(build.macos_stamp_parts(env, host) or [])
        floor_env, _ = build.macos_build_flags("x86_64", "11.0")
        floored = build.stamp_key(
            build.macos_stamp_parts(floor_env, host) or [])
        self.assertNotEqual(modern, floored)


class MacosRestampTests(unittest.TestCase):
    def test_liquid_rebuilds_when_floor_changes(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "lib-liquid")
            env, host = build.macos_build_flags("x86_64", "11.0")
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_liquid(prefix, 2, dry_run=True,
                                   env=env, host=host)
            out = buf.getvalue()
            self.assertIn("liquid-dsp flags changed; rebuilding", out)
            self.assertNotIn("already built; skipping", out)

    def test_soapy_rebuilds_when_floor_changes(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "soapy")
            env, host = build.macos_build_flags("x86_64", "11.0")
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_soapy(prefix, "Release", 2, dry_run=True,
                                  env=env, host=host)
            out = buf.getvalue()
            self.assertIn("SoapySDR flags changed; rebuilding", out)
            self.assertNotIn("already built; skipping", out)

    def test_module_key_covers_floor(self):
        from unittest import mock
        seen = {}

        def spy(prefix, name, key=None, adopt=True):
            seen[name] = key
            return True

        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                with mock.patch.object(build, "stamp_valid",
                                        side_effect=spy):
                    env, _ = build.macos_build_flags("x86_64")
                    build.soapy_module(
                        "SoapyAudio", "https://example.invalid/SoapyAudio",
                        prefix, "Release", 2, None, True, env=env)
                    modern = seen["mod-soapyaudio"]
                    floor_env, _ = build.macos_build_flags(
                        "x86_64", "11.0")
                    build.soapy_module(
                        "SoapyAudio", "https://example.invalid/SoapyAudio",
                        prefix, "Release", 2, None, True, env=floor_env)
                    floored = seen["mod-soapyaudio"]
        self.assertIsNotNone(modern)
        self.assertNotEqual(modern, floored)

    def test_modern_build_adopts_legacy_stamp(self):
        import io
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "lib-liquid")
            os.makedirs(os.path.join(prefix, "lib"))
            with open(os.path.join(prefix, "lib", "libliquid.a"), "w") as handle:
                handle.write("x")
            env, host = build.macos_build_flags("x86_64")
            buf = io.StringIO()
            with redirect_stdout(buf):
                build.build_liquid(prefix, 2, dry_run=False,
                                   env=env, host=host)
            self.assertIn("liquid-dsp already built; skipping",
                          buf.getvalue())

    def test_missing_static_lib_purges_shared_and_rebuilds(self):
        import io
        from contextlib import redirect_stdout
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            libdir = os.path.join(prefix, "lib")
            os.makedirs(libdir)
            stale = os.path.join(libdir, "libliquid.so.1")
            with open(stale, "w") as handle:
                handle.write("x")
            build.mark_done(prefix, "lib-liquid")
            env, host = build.macos_build_flags("x86_64")
            buf = io.StringIO()
            with redirect_stdout(buf):
                with mock.patch.object(build, "run") as run_mock, \
                        mock.patch.object(build, "git_clone"):
                    build.build_liquid(prefix, 2, dry_run=False,
                                       env=env, host=host)
            self.assertFalse(os.path.exists(stale))
            self.assertNotIn("liquid-dsp already built; skipping",
                             buf.getvalue())
            self.assertTrue(run_mock.called)


class MacosPrefixFlavorTests(unittest.TestCase):
    def test_matching_flavor_keeps_prefix(self):
        with tempfile.TemporaryDirectory() as prefix:
            with open(os.path.join(prefix, "macos-flavor"), "w") as handle:
                handle.write("x86_64|x86_64-apple-darwin|11.0\n")
            sentinel = os.path.join(prefix, "keep")
            with open(sentinel, "w") as handle:
                handle.write("x")
            for _ in range(2):
                build.ensure_macos_prefix_flavor(
                    prefix, "x86_64", "x86_64-apple-darwin", "11.0", False)
            self.assertTrue(os.path.isfile(sentinel))

    def test_mismatch_wipes_prefix(self):
        with tempfile.TemporaryDirectory() as prefix:
            sentinel = os.path.join(prefix, "stale")
            with open(sentinel, "w") as handle:
                handle.write("x")
            with open(os.path.join(prefix, "macos-flavor"), "w") as handle:
                handle.write("x86_64|None|None\n")
            build.ensure_macos_prefix_flavor(prefix, "x86_64",
                                             "x86_64-apple-darwin", "11.0",
                                             False)
            self.assertFalse(os.path.exists(sentinel))
            with open(os.path.join(prefix, "macos-flavor")) as handle:
                self.assertEqual(handle.read().strip(),
                                 "x86_64|x86_64-apple-darwin|11.0")

    def test_unknown_provenance_wipes_only_for_floor(self):
        with tempfile.TemporaryDirectory() as prefix:
            sentinel = os.path.join(prefix, "stale")
            with open(sentinel, "w") as handle:
                handle.write("x")
            build.ensure_macos_prefix_flavor(prefix, "arm64", None, "11.0",
                                             False)
            self.assertFalse(os.path.exists(sentinel))
        with tempfile.TemporaryDirectory() as prefix:
            sentinel = os.path.join(prefix, "keep")
            with open(sentinel, "w") as handle:
                handle.write("x")
            build.ensure_macos_prefix_flavor(prefix, "arm64", None, None,
                                             False)
            self.assertTrue(os.path.isfile(sentinel))
            with open(os.path.join(prefix, "macos-flavor")) as handle:
                self.assertEqual(handle.read().strip(), "arm64|None|None")

    def test_skip_deps_never_wipes(self):
        with tempfile.TemporaryDirectory() as prefix:
            sentinel = os.path.join(prefix, "keep")
            with open(sentinel, "w") as handle:
                handle.write("x")
            with open(os.path.join(prefix, "macos-flavor"), "w") as handle:
                handle.write("x86_64|None|None\n")
            with self.assertRaises(SystemExit):
                build.ensure_macos_prefix_flavor(prefix, "x86_64",
                                                 "x86_64-apple-darwin",
                                                 "11.0", True)
            self.assertTrue(os.path.isfile(sentinel))

    def test_dry_run_changes_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.ensure_macos_prefix_flavor(prefix, "x86_64", None, "11.0",
                                             False, dry_run=True)
            self.assertFalse(os.path.exists(
                os.path.join(prefix, "macos-flavor")))


class OtoolDeploymentFloorsTests(unittest.TestCase):
    def test_reads_minos_from_build_version(self):
        text = ("Load command 12\n"
                "      cmd LC_BUILD_VERSION\n"
                "  cmdsize 32\n"
                " platform 1\n"
                "    minos 11.0\n"
                "      sdk 14.5\n")
        self.assertEqual(build.otool_deployment_floors(text), {"11.0"})

    def test_reads_version_from_version_min(self):
        text = ("Load command 8\n"
                "      cmd LC_VERSION_MIN_MACOSX\n"
                "  cmdsize 16\n"
                "  version 10.15\n"
                "      sdk 10.15\n")
        self.assertEqual(build.otool_deployment_floors(text), {"10.15"})

    def test_ignores_source_version(self):
        text = ("Load command 7\n"
                "      cmd LC_SOURCE_VERSION\n"
                "  cmdsize 16\n"
                "  version 615.0\n")
        self.assertEqual(build.otool_deployment_floors(text), set())


class NormalizeIioHeadersTests(unittest.TestCase):
    def test_mirrors_flat_header(self):
        with tempfile.TemporaryDirectory() as prefix:
            inc = os.path.join(prefix, "include")
            os.makedirs(inc)
            with open(os.path.join(inc, "iio.h"), "w") as handle:
                handle.write("x")
            build.normalize_iio_headers(prefix)
            dest = os.path.join(inc, "iio", "iio.h")
            self.assertTrue(os.path.isfile(dest))
            with open(dest) as handle:
                self.assertEqual(handle.read(), "x")

    def test_leaves_existing_subdir_alone(self):
        with tempfile.TemporaryDirectory() as prefix:
            inc = os.path.join(prefix, "include")
            os.makedirs(os.path.join(inc, "iio"))
            with open(os.path.join(inc, "iio.h"), "w") as handle:
                handle.write("flat")
            with open(os.path.join(inc, "iio", "iio.h"), "w") as handle:
                handle.write("real")
            build.normalize_iio_headers(prefix)
            with open(os.path.join(inc, "iio", "iio.h")) as handle:
                self.assertEqual(handle.read(), "real")

    def test_mirrors_subdir_to_flat(self):
        with tempfile.TemporaryDirectory() as prefix:
            inc = os.path.join(prefix, "include")
            os.makedirs(os.path.join(inc, "iio"))
            with open(os.path.join(inc, "iio", "iio.h"), "w") as handle:
                handle.write("x")
            build.normalize_iio_headers(prefix)
            dest = os.path.join(inc, "iio.h")
            self.assertTrue(os.path.isfile(dest))
            with open(dest) as handle:
                self.assertEqual(handle.read(), "x")

    def test_missing_header_is_noop(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.normalize_iio_headers(prefix)
            self.assertFalse(
                os.path.exists(os.path.join(prefix, "include", "iio")))

    def test_dry_run_logs_only(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.normalize_iio_headers(prefix, dry_run=True)
            self.assertFalse(os.path.exists(os.path.join(prefix, "include")))


class LinkPathTests(unittest.TestCase):
    def test_adds_ldflags(self):
        env = build.with_link_path(
            {}, "/opt/homebrew/opt/libusb/lib")
        self.assertEqual(
            env["LDFLAGS"], "-L/opt/homebrew/opt/libusb/lib")

    def test_appends_to_existing(self):
        env = build.with_link_path(
            {"LDFLAGS": "-arch x86_64"}, "/x/lib")
        self.assertEqual(env["LDFLAGS"], "-arch x86_64 -L/x/lib")


class SoapyInstallCompleteTests(unittest.TestCase):
    def test_complete_install(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            for name in ("libSoapySDR.dylib", "libSoapySDR.0.8.dylib"):
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            self.assertTrue(build.soapy_install_complete(prefix))

    def test_missing_versioned_library(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            with open(os.path.join(lib, "libSoapySDR.dylib"), "w") as handle:
                handle.write("x")
            self.assertFalse(build.soapy_install_complete(prefix))

    def test_missing_dev_link(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            with open(os.path.join(lib, "libSoapySDR.0.8.dylib"),
                      "w") as handle:
                handle.write("x")
            self.assertFalse(build.soapy_install_complete(prefix))

    def test_dangling_symlink_counts_as_missing(self):
        try:
            with tempfile.TemporaryDirectory() as prefix:
                lib = os.path.join(prefix, "lib")
                os.makedirs(lib)
                with open(os.path.join(lib, "libSoapySDR.dylib"),
                          "w") as handle:
                    handle.write("x")
                os.symlink(os.path.join(lib, "nowhere.dylib"),
                           os.path.join(lib, "libSoapySDR.0.8.dylib"))
                self.assertFalse(build.soapy_install_complete(prefix))
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable")


class BuildSoapyTests(unittest.TestCase):
    def test_skip_when_install_complete(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            for name in ("libSoapySDR.dylib", "libSoapySDR.0.8.dylib"):
                with open(os.path.join(lib, name), "w") as handle:
                    handle.write("x")
            os.makedirs(os.path.join(prefix, "stamps"))
            with open(build.stamp_path(prefix, "soapy"), "w") as handle:
                handle.write("ok\n")
            with mock.patch.object(build, "run") as run, \
                    mock.patch.object(build, "git_clone") as clone:
                build.build_soapy(prefix, "Release", 2)
            run.assert_not_called()
            clone.assert_not_called()

    def test_rebuild_when_install_incomplete(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib")
            os.makedirs(lib)
            with open(os.path.join(lib, "libSoapySDR.dylib"), "w") as handle:
                handle.write("x")
            os.makedirs(os.path.join(prefix, "stamps"))
            with open(build.stamp_path(prefix, "soapy"), "w") as handle:
                handle.write("ok\n")
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"), \
                    mock.patch.object(build, "run") as run, \
                    mock.patch.object(build, "git_clone"):
                build.build_soapy(prefix, "Release", 2)
            self.assertTrue(run.called)
            with open(build.stamp_path(prefix, "soapy")) as handle:
                self.assertEqual(handle.read(), "ok\n")

    def test_dry_run_keeps_stamp(self):
        with tempfile.TemporaryDirectory() as prefix:
            os.makedirs(os.path.join(prefix, "stamps"))
            with open(build.stamp_path(prefix, "soapy"), "w") as handle:
                handle.write("ok\n")
            build.build_soapy(prefix, "Release", 2, dry_run=True)
            self.assertTrue(
                os.path.exists(build.stamp_path(prefix, "soapy")))


class VerifyBundleInputsTests(unittest.TestCase):
    def test_noop_off_darwin(self):
        from unittest import mock
        with mock.patch.object(build.platform, "system",
                               return_value="Linux"):
            with mock.patch.object(build.subprocess, "run") as run:
                build.verify_macos_bundle_inputs("/nonexistent")
        run.assert_not_called()

    def test_dry_run_logs_only(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.verify_macos_bundle_inputs(prefix, dry_run=True)

    def test_no_app_is_an_error(self):
        from unittest import mock
        # The app glob scans the real build tree, so a machine with a
        # built app would find one: force the empty case explicitly.
        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                with mock.patch.object(build.glob, "glob",
                                       return_value=[]):
                    with self.assertRaises(SystemExit):
                        build.verify_macos_bundle_inputs(prefix)

    def _run_gate(self, prefix, app, lib_present):
        from types import SimpleNamespace
        from unittest import mock
        lib = os.path.join(prefix, "lib")
        os.makedirs(lib, exist_ok=True)
        if lib_present:
            with open(os.path.join(lib, "libSoapySDR.0.8.dylib"),
                      "w") as handle:
                handle.write("x")
        real_glob = build.glob.glob

        def fake_glob(pattern, recursive=False):
            if "CubicSDR.app" in pattern:
                return [app]
            return real_glob(pattern, recursive=recursive)

        def fake_run(cmd, **kwargs):
            if cmd[:2] == ["otool", "-l"]:
                return SimpleNamespace(
                    stdout="path %s (offset 12)\n" % lib, returncode=0)
            if cmd[:2] == ["otool", "-L"]:
                return SimpleNamespace(
                    stdout=("\t%s:\n"
                            "\t@rpath/libSoapySDR.0.8.dylib "
                            "(compatibility version 0.0.0)\n") % cmd[2],
                    returncode=0)
            raise AssertionError(cmd)

        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"):
            with mock.patch.object(build.glob, "glob",
                                   side_effect=fake_glob):
                with mock.patch.object(build.subprocess, "run",
                                       side_effect=fake_run):
                    build.verify_macos_bundle_inputs(prefix)

    def test_pass_when_all_resolve(self):
        with tempfile.TemporaryDirectory() as prefix:
            app = os.path.join(prefix, "CubicSDR")
            with open(app, "w") as handle:
                handle.write("x")
            self._run_gate(prefix, app, True)

    def test_missing_library_is_an_error(self):
        with tempfile.TemporaryDirectory() as prefix:
            app = os.path.join(prefix, "CubicSDR")
            with open(app, "w") as handle:
                handle.write("x")
            with self.assertRaises(SystemExit):
                self._run_gate(prefix, app, False)


class SoapyModuleEnvTests(unittest.TestCase):
    def test_env_forwarded_to_cmake(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            env = {"CMAKE_OSX_ARCHITECTURES": "x86_64"}
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                with mock.patch.object(build, "git_clone"), \
                        mock.patch.object(build, "cmake_build") as cmake:
                    build.soapy_module("TestMod",
                                       "https://example.com/mod", prefix,
                                       "Release", 2, None, dry_run=False,
                                       extra=[], env=env)
            self.assertEqual(cmake.call_args[0][8], env)

    def test_arch_change_invalidates_stamp(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            cross = {"CMAKE_OSX_ARCHITECTURES": "x86_64"}
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                with mock.patch.object(build, "git_clone"), \
                        mock.patch.object(build, "cmake_build") as cmake:
                    build.soapy_module("TestMod",
                                       "https://example.com/mod", prefix,
                                       "Release", 2, None, dry_run=False,
                                       extra=[], env=cross)
                    self.assertEqual(cmake.call_count, 1)
                    build.soapy_module("TestMod",
                                       "https://example.com/mod", prefix,
                                       "Release", 2, None, dry_run=False,
                                       extra=[], env=cross)
                    self.assertEqual(cmake.call_count, 1)
                    build.soapy_module("TestMod",
                                       "https://example.com/mod", prefix,
                                       "Release", 2, None, dry_run=False,
                                       extra=[])
                    self.assertEqual(cmake.call_count, 2)


class NormalizeMacosLoadPathsTests(unittest.TestCase):
    def _gate(self, prefix, otool_stdout, lib_present=True):
        from types import SimpleNamespace
        from unittest import mock
        moddir = os.path.join(prefix, "lib", "SoapySDR", "modules0.8")
        os.makedirs(moddir, exist_ok=True)
        module = os.path.join(moddir, "librtlsdrSupport.so")
        with open(module, "w") as handle:
            handle.write("x")
        if lib_present:
            with open(os.path.join(prefix, "lib",
                                   "libSoapySDR.0.8.dylib"), "w") as handle:
                handle.write("x")
        calls = []

        def fake_subprocess(cmd, **kwargs):
            self.assertEqual(cmd[:2], ["otool", "-L"])
            return SimpleNamespace(stdout=otool_stdout, returncode=0)

        def fake_run(cmd, **kwargs):
            calls.append(cmd)

        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"):
            with mock.patch.object(build.subprocess, "run",
                                   side_effect=fake_subprocess):
                with mock.patch.object(build, "run",
                                       side_effect=fake_run):
                    with mock.patch.object(build, "require"):
                        build.normalize_macos_load_paths(prefix)
        return calls

    def test_rewrites_rpath_ref(self):
        with tempfile.TemporaryDirectory() as prefix:
            os.makedirs(os.path.join(prefix, "lib"))
            out = "\t%s:\n\t@rpath/libSoapySDR.0.8.dylib (compat)\n"
            calls = self._gate(prefix, out % "librtlsdrSupport.so")
        changed = sorted(os.path.basename(call[4]) for call in calls)
        self.assertEqual(changed,
                         ["libSoapySDR.0.8.dylib", "librtlsdrSupport.so"])
        module_call = [call for call in calls
                       if call[4].endswith("librtlsdrSupport.so")]
        self.assertEqual(module_call[0][:3],
                         ["install_name_tool", "-change",
                          "@rpath/libSoapySDR.0.8.dylib"])
        self.assertTrue(module_call[0][3].endswith("libSoapySDR.0.8.dylib"))

    def test_transitive_build_tree_lib_is_rewritten(self):
        with tempfile.TemporaryDirectory() as prefix:
            os.makedirs(os.path.join(prefix, "lib"))
            builddir = os.path.join(prefix, "build", "libad9361", "src")
            os.makedirs(builddir)
            with open(os.path.join(builddir, "libad9361.dylib"),
                      "w") as handle:
                handle.write("x")
            with open(os.path.join(prefix, "lib", "libxml2.16.dylib"),
                      "w") as handle:
                handle.write("x")
            out = "\tlibad9361.dylib:\n\t@rpath/libxml2.16.dylib (compat)\n"
            calls = self._gate(prefix, out)
        changed = sorted(os.path.basename(call[4]) for call in calls)
        self.assertEqual(changed,
                         ["libSoapySDR.0.8.dylib", "libad9361.dylib",
                          "librtlsdrSupport.so", "libxml2.16.dylib"])
        ad9361_call = [call for call in calls
                       if call[4].endswith("libad9361.dylib")]
        self.assertEqual(ad9361_call[0][1:4],
                         ["-change", "@rpath/libxml2.16.dylib",
                          os.path.join(prefix, "lib", "libxml2.16.dylib")])

    def test_absolute_ref_is_untouched(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            moddir = os.path.join(prefix, "lib", "SoapySDR", "modules0.8")
            os.makedirs(moddir)
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"):
                with mock.patch.object(build.subprocess, "run") as otool, \
                        mock.patch.object(build, "run") as run, \
                        mock.patch.object(build, "require"):
                    from types import SimpleNamespace
                    otool.return_value = SimpleNamespace(
                        stdout="\tmod:\n\t/usr/lib/libz.dylib\n",
                        returncode=0)
                    build.normalize_macos_load_paths(prefix)
            run.assert_not_called()

    def test_missing_target_is_an_error(self):
        with tempfile.TemporaryDirectory() as prefix:
            os.makedirs(os.path.join(prefix, "lib"))
            out = "\tmod:\n\t@rpath/libSoapySDR.0.8.dylib (compat)\n"
            with self.assertRaises(SystemExit):
                self._gate(prefix, out, lib_present=False)

    def test_noop_off_darwin(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build.platform, "system",
                                   return_value="Linux"):
                with mock.patch.object(build.subprocess, "run") as otool:
                    build.normalize_macos_load_paths(prefix)
            otool.assert_not_called()

    def test_dry_run_logs_only(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.normalize_macos_load_paths(prefix, dry_run=True)


class GitCloneTests(unittest.TestCase):
    def _make_origin(self, tmp, tag=None):
        import subprocess
        origin = os.path.join(tmp, "origin")
        subprocess.run(["git", "init", "-q", origin], check=True)
        subprocess.run(["git", "-C", origin, "config", "user.email", "t@t"],
                       check=True)
        subprocess.run(["git", "-C", origin, "config", "user.name", "t"],
                       check=True)
        subprocess.run(["git", "-C", origin, "config", "commit.gpgsign",
                        "false"], check=True)
        with open(os.path.join(origin, "f.txt"), "w") as handle:
            handle.write("x")
        subprocess.run(["git", "-C", origin, "add", "."], check=True)
        subprocess.run(["git", "-C", origin, "commit", "-qm", "init"],
                       check=True)
        if tag:
            subprocess.run(["git", "-C", origin, "tag", tag], check=True)
        return origin

    def _git(self, *args):
        import subprocess
        return subprocess.run(["git"] + list(args), capture_output=True,
                              text=True, check=True)

    def test_reuses_checkout_at_pinned_tag(self):
        import shutil
        from unittest import mock
        if shutil.which("git") is None:
            self.skipTest("git not available")
        with tempfile.TemporaryDirectory() as tmp:
            origin = self._make_origin(tmp, tag="v0.3")
            dest = os.path.join(tmp, "libad9361")
            build.git_clone(origin, dest, branch="v0.3")
            with mock.patch.object(build, "run") as run:
                build.git_clone(origin, dest, branch="v0.3")
            run.assert_not_called()

    def test_reclones_checkout_predating_pin(self):
        import shutil
        if shutil.which("git") is None:
            self.skipTest("git not available")
        with tempfile.TemporaryDirectory() as tmp:
            origin = self._make_origin(tmp)
            dest = os.path.join(tmp, "libad9361")
            build.git_clone(origin, dest)
            marker = os.path.join(dest, "stale.txt")
            with open(marker, "w") as handle:
                handle.write("stale")
            self._git("-C", origin, "tag", "v0.3")
            build.git_clone(origin, dest, branch="v0.3")
            self.assertFalse(os.path.exists(marker))
            head = self._git("-C", dest, "rev-parse", "HEAD")
            want = self._git("-C", origin, "rev-parse", "v0.3^{commit}")
            self.assertEqual(head.stdout.strip(), want.stdout.strip())


class ClangBuiltinsLibTests(unittest.TestCase):
    def _make_llvm(self, root, arch, versions):
        for version in versions:
            if arch == "x64":
                libdir = os.path.join(root, "x64", "lib", "clang", version,
                                      "lib", "windows")
                name = "clang_rt.builtins-x86_64.lib"
            else:
                libdir = os.path.join(root, "lib", "clang", version,
                                      "lib", "windows")
                name = "clang_rt.builtins-i386.lib"
            os.makedirs(libdir)
            with open(os.path.join(libdir, name), "w") as handle:
                handle.write("stub")

    def test_x64_finds_builtins(self):
        with tempfile.TemporaryDirectory() as llvm_dir:
            self._make_llvm(llvm_dir, "x64", ["17"])
            found = build.clang_builtins_lib(llvm_dir, "x64")
            self.assertTrue(found.endswith("clang_rt.builtins-x86_64.lib"))
            self.assertIn(os.path.join("x64", "lib", "clang", "17"), found)

    def test_newest_llvm_wins(self):
        with tempfile.TemporaryDirectory() as llvm_dir:
            self._make_llvm(llvm_dir, "x64", ["16", "17"])
            found = build.clang_builtins_lib(llvm_dir, "x64")
            self.assertIn(os.path.join("clang", "17"), found)

    def test_x86_layout(self):
        with tempfile.TemporaryDirectory() as llvm_dir:
            self._make_llvm(llvm_dir, "x86", ["17"])
            found = build.clang_builtins_lib(llvm_dir, "x86")
            self.assertTrue(found.endswith("clang_rt.builtins-i386.lib"))

    def test_missing_install_fails(self):
        with tempfile.TemporaryDirectory() as llvm_dir:
            with self.assertRaises(SystemExit):
                build.clang_builtins_lib(llvm_dir, "x64")


class BoostLibDirTests(unittest.TestCase):
    def test_pinned_version_wins(self):
        with tempfile.TemporaryDirectory() as boost_root:
            os.makedirs(os.path.join(boost_root, "lib64-msvc-14.0"))
            pinned = os.path.join(boost_root,
                                  "lib64-msvc-%s" % build.BOOST_MSVC)
            os.makedirs(pinned)
            self.assertEqual(build.boost_lib_dir(boost_root, "x64"), pinned)

    def test_newest_fallback(self):
        with tempfile.TemporaryDirectory() as boost_root:
            os.makedirs(os.path.join(boost_root, "lib64-msvc-14.0"))
            second = os.path.join(boost_root, "lib64-msvc-14.9")
            os.makedirs(second)
            self.assertEqual(build.boost_lib_dir(boost_root, "x64"), second)

    def test_x86_tag(self):
        with tempfile.TemporaryDirectory() as boost_root:
            pinned = os.path.join(boost_root,
                                  "lib32-msvc-%s" % build.BOOST_MSVC)
            os.makedirs(pinned)
            self.assertEqual(build.boost_lib_dir(boost_root, "x86"), pinned)

    def test_nothing_installed_builds_default(self):
        with tempfile.TemporaryDirectory() as boost_root:
            self.assertEqual(
                build.boost_lib_dir(boost_root, "x64"),
                os.path.join(boost_root, "lib64-msvc-%s" % build.BOOST_MSVC))

    def test_dry_run_builds_default(self):
        with tempfile.TemporaryDirectory() as boost_root:
            os.makedirs(os.path.join(boost_root, "lib64-msvc-14.0"))
            self.assertEqual(
                build.boost_lib_dir(boost_root, "x64", dry_run=True),
                os.path.join(boost_root, "lib64-msvc-%s" % build.BOOST_MSVC))


class StampTests(unittest.TestCase):
    def test_missing_stamp_is_invalid(self):
        with tempfile.TemporaryDirectory() as prefix:
            self.assertFalse(build.stamp_valid(prefix, "step"))

    def test_unkeyed_stamp_is_valid(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step")
            self.assertTrue(build.stamp_valid(prefix, "step"))

    def test_matching_key_is_valid(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step", key="abc")
            self.assertTrue(build.stamp_valid(prefix, "step", key="abc"))

    def test_mismatched_key_is_invalid(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step", key="abc")
            self.assertFalse(build.stamp_valid(prefix, "step", key="xyz"))

    def test_legacy_stamp_is_adopted(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step")
            self.assertTrue(build.stamp_valid(prefix, "step", key="abc"))
            self.assertTrue(build.stamp_valid(prefix, "step", key="abc"))

    def test_adopt_can_be_refused(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step")
            self.assertFalse(
                build.stamp_valid(prefix, "step", key="abc", adopt=False))

    def test_dry_run_writes_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "step", dry_run=True)
            self.assertFalse(build.stamp_valid(prefix, "step"))


class StageDllsTests(unittest.TestCase):
    def _write(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as handle:
            handle.write("stub")

    def test_copies_sibling_dlls(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib", "foo.lib")
            self._write(lib)
            self._write(os.path.join(prefix, "lib", "foo.dll"))
            build.stage_dlls([lib], prefix)
            self.assertTrue(
                os.path.isfile(os.path.join(prefix, "bin", "foo.dll")))

    def test_skips_dlls_already_in_place(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "bin", "foo.lib")
            staged = os.path.join(prefix, "bin", "foo.dll")
            self._write(lib)
            self._write(staged)
            before = os.stat(staged).st_mtime_ns
            build.stage_dlls([lib], prefix)
            self.assertEqual(os.stat(staged).st_mtime_ns, before)

    def test_dry_run_stages_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib", "foo.lib")
            self._write(lib)
            self._write(os.path.join(prefix, "lib", "foo.dll"))
            build.stage_dlls([lib], prefix, dry_run=True)
            self.assertFalse(os.path.exists(os.path.join(prefix, "bin")))


class StageRuntimeWindowsTests(unittest.TestCase):
    def _write(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as handle:
            handle.write("stub")

    def test_stages_bins_and_modules(self):
        with tempfile.TemporaryDirectory() as prefix:
            with tempfile.TemporaryDirectory() as out:
                self._write(os.path.join(prefix, "bin", "foo.dll"))
                self._write(os.path.join(prefix, "lib", "SoapySDR",
                                         "modules0.8", "mod.dll"))
                build.stage_runtime_windows(prefix, out)
                self.assertTrue(os.path.isfile(os.path.join(out, "foo.dll")))
                self.assertTrue(os.path.isfile(
                    os.path.join(out, "modules", "mod.dll")))

    def test_prunes_deselected_modules(self):
        with tempfile.TemporaryDirectory() as prefix:
            with tempfile.TemporaryDirectory() as out:
                self._write(os.path.join(prefix, "lib", "SoapySDR",
                                         "modules0.8", "mod.dll"))
                stale = os.path.join(out, "modules", "stale.dll")
                self._write(stale)
                build.stage_runtime_windows(prefix, out)
                self.assertFalse(os.path.exists(stale))
                self.assertTrue(os.path.isfile(
                    os.path.join(out, "modules", "mod.dll")))

    def test_dry_run_stages_nothing(self):
        with tempfile.TemporaryDirectory() as prefix:
            with tempfile.TemporaryDirectory() as parent:
                out = os.path.join(parent, "staged")
                self._write(os.path.join(prefix, "bin", "foo.dll"))
                build.stage_runtime_windows(prefix, out, dry_run=True)
                self.assertFalse(os.path.exists(out))


class DmgPackageRetryTests(unittest.TestCase):
    def test_success_runs_once(self):
        from unittest import mock
        with mock.patch.object(build, "run") as run_mock, \
                mock.patch.object(build, "log_dmg_forensics") as forensics_mock:
            build.run_dmg_package("fake-dir")
        run_mock.assert_called_once_with(
            ["cpack", "-G", "DragNDrop"], cwd="fake-dir", dry_run=False)
        forensics_mock.assert_not_called()

    def test_failure_collects_forensics_and_retries(self):
        import subprocess
        from unittest import mock
        err = subprocess.CalledProcessError(1, ["cpack"])
        with mock.patch.object(build, "run",
                               side_effect=[err, None]) as run_mock, \
                mock.patch.object(build, "log_dmg_forensics") as forensics_mock:
            build.run_dmg_package("fake-dir")
        self.assertEqual(run_mock.call_count, 2)
        forensics_mock.assert_called_once_with(
            os.path.join("fake-dir", "_CPack_Packages", "Darwin",
                         "DragNDrop"))

    def test_double_failure_raises(self):
        import subprocess
        from unittest import mock
        err = subprocess.CalledProcessError(1, ["cpack"])
        with mock.patch.object(build, "run", side_effect=err), \
                mock.patch.object(build, "log_dmg_forensics"):
            with self.assertRaises(subprocess.CalledProcessError):
                build.run_dmg_package("fake-dir")

    def test_forensics_never_raises(self):
        import io
        from contextlib import redirect_stdout
        from unittest import mock
        with tempfile.TemporaryDirectory() as pkgdir:
            with mock.patch.object(build.subprocess, "run",
                                   side_effect=OSError("no hdiutil")):
                buf = io.StringIO()
                with redirect_stdout(buf):
                    build.log_dmg_forensics(pkgdir)
        self.assertIn("dmg forensics", buf.getvalue())

    def test_forensics_verifies_existing_image(self):
        import io
        import subprocess
        from contextlib import redirect_stdout
        from unittest import mock
        with tempfile.TemporaryDirectory() as pkgdir:
            temp_image = os.path.join(pkgdir, "temp.dmg")
            with open(temp_image, "w") as handle:
                handle.write("stub")
            cmds = []

            def fake_run(cmd, **kwargs):
                cmds.append(cmd)
                return subprocess.CompletedProcess(cmd, 0, "ok\n", "")

            with mock.patch.object(build.subprocess, "run",
                                   side_effect=fake_run):
                with redirect_stdout(io.StringIO()):
                    build.log_dmg_forensics(pkgdir)
        self.assertIn(["hdiutil", "verify", temp_image], cmds)
        self.assertEqual(len(cmds), 5)


class FetchHamlibWindowsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.prefix = self.tmp.name
        dest = os.path.join(
            self.prefix, "src", "hamlib-w64-" + build.HAMLIB_VERSION)
        os.makedirs(os.path.join(dest, "lib", "msvc"))

    def tearDown(self):
        self.tmp.cleanup()

    def run_fetch(self):
        from unittest import mock
        with mock.patch.object(build, "download") as dl, \
                mock.patch.object(build, "run") as run, \
                mock.patch.object(build, "msvc_lib_exe",
                                  return_value="lib"):
            build.fetch_hamlib_windows(self.prefix, "x64")
        return dl, run

    def test_current_stamp_skips(self):
        build.mark_done(self.prefix, "hamlib", key=build.HAMLIB_VERSION)
        _dl, run = self.run_fetch()
        run.assert_not_called()

    def test_old_version_stamp_refetches(self):
        build.mark_done(self.prefix, "hamlib", key="4.4")
        _dl, run = self.run_fetch()
        run.assert_called_once()

    def test_unkeyed_stamp_refetches(self):
        build.mark_done(self.prefix, "hamlib")
        _dl, run = self.run_fetch()
        run.assert_called_once()


class SignMacosBinariesTests(unittest.TestCase):
    def test_dry_run_signs_nothing(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build, "run") as run:
                build.sign_macos_binaries(prefix, dry_run=True)
            run.assert_not_called()

    def test_off_macos_signs_nothing(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            with mock.patch.object(build.platform, "system",
                                   return_value="Linux"), \
                    mock.patch.object(build, "run") as run:
                build.sign_macos_binaries(prefix)
            run.assert_not_called()

    def test_darwin_signs_prefix_libraries(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            lib = os.path.join(prefix, "lib", "libdemo.dylib")
            os.makedirs(os.path.dirname(lib))
            with open(lib, "w") as handle:
                handle.write("stub")
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"), \
                    mock.patch.object(build, "run") as run:
                build.sign_macos_binaries(prefix)
            run.assert_any_call(
                ["/usr/bin/codesign", "--force", "--sign", "-", lib])


class ConfigureStampTests(unittest.TestCase):
    def test_missing_cache_needs_configure(self):
        with tempfile.TemporaryDirectory() as build_dir:
            self.assertFalse(
                build.configure_up_to_date(build_dir, ["cmake", "."]))

    def test_missing_stamp_needs_configure(self):
        with tempfile.TemporaryDirectory() as build_dir:
            with open(os.path.join(build_dir, "CMakeCache.txt"), "w") as handle:
                handle.write("cache")
            self.assertFalse(
                build.configure_up_to_date(build_dir, ["cmake", "."]))

    def test_matching_stamp_skips_configure(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as build_dir:
            with open(os.path.join(build_dir, "CMakeCache.txt"), "w") as handle:
                handle.write("cache")
            cmd = ["cmake", "--preset", "windows", "-DFOO=1"]
            with open(build.configure_stamp_path(build_dir), "w") as handle:
                handle.write("%s\n" % build.stamp_key(cmd))
            self.assertTrue(build.configure_up_to_date(build_dir, cmd))
            with mock.patch.object(build, "run") as run:
                build.run_configure(build_dir, cmd)
            run.assert_not_called()

    def test_changed_flags_reconfigure(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as build_dir:
            with open(os.path.join(build_dir, "CMakeCache.txt"), "w") as handle:
                handle.write("cache")
            with open(build.configure_stamp_path(build_dir), "w") as handle:
                handle.write("%s\n" % build.stamp_key(["cmake", "."]))
            self.assertFalse(build.configure_up_to_date(
                build_dir, ["cmake", ".", "-DFOO=1"]))
            with mock.patch.object(build, "run") as run:
                build.run_configure(build_dir, ["cmake", ".", "-DFOO=1"])
            run.assert_called_once()
            with open(build.configure_stamp_path(build_dir)) as handle:
                self.assertEqual(handle.read().strip(),
                                 build.stamp_key(["cmake", ".", "-DFOO=1"]))

    def test_env_enters_stamp_key(self):
        with tempfile.TemporaryDirectory() as build_dir:
            with open(os.path.join(build_dir, "CMakeCache.txt"), "w") as handle:
                handle.write("cache")
            cmd = ["cmake", "."]
            with open(build.configure_stamp_path(build_dir), "w") as handle:
                parts = list(cmd) + sorted({"A": "1"}.items())
                handle.write("%s\n" % build.stamp_key(parts))
            self.assertTrue(
                build.configure_up_to_date(build_dir, cmd, {"A": "1"}))
            self.assertFalse(
                build.configure_up_to_date(build_dir, cmd, {"A": "2"}))


class PrefixLookupTests(unittest.TestCase):
    def test_missing_fallback_returned(self):
        with tempfile.TemporaryDirectory() as prefix:
            self.assertEqual(
                build.find_prefix_file(prefix, "nope.lib", missing="nope.lib"),
                "nope.lib")

    def test_missing_without_fallback_exits(self):
        with tempfile.TemporaryDirectory() as prefix:
            with self.assertRaises(SystemExit):
                build.find_prefix_file(prefix, "nope.lib")

    def test_header_dir_matches_real_when_present(self):
        with tempfile.TemporaryDirectory() as prefix:
            inc = os.path.join(prefix, "include")
            os.makedirs(inc)
            with open(os.path.join(inc, "rtl-sdr.h"), "w") as handle:
                handle.write("x")
            self.assertEqual(
                build.header_dir(prefix, "rtl-sdr.h", True),
                build.header_dir(prefix, "rtl-sdr.h", False))

    def test_header_dir_falls_back_when_absent(self):
        with tempfile.TemporaryDirectory() as prefix:
            self.assertEqual(build.header_dir(prefix, "rtl-sdr.h", True),
                             os.path.join(prefix, "include"))


class MacosCodesignTests(unittest.TestCase):
    def test_skips_off_macos(self):
        from unittest import mock
        with mock.patch.object(build.platform, "system",
                               return_value="Linux"), \
                mock.patch.object(build.subprocess, "run") as run:
            build.verify_macos_codesign()
        run.assert_not_called()

    def test_dry_run_skips(self):
        from unittest import mock
        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"), \
                mock.patch.object(build.subprocess, "run") as run:
            build.verify_macos_codesign(dry_run=True)
        run.assert_not_called()

    def test_missing_staged_app_exits(self):
        from unittest import mock
        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"), \
                mock.patch.object(build, "staged_macos_apps",
                                  return_value=[]):
            with self.assertRaises(SystemExit):
                build.verify_macos_codesign()

    def test_invalid_signature_exits(self):
        from unittest import mock
        proc = mock.Mock()
        proc.returncode = 1
        proc.stderr = "invalid signature\n"
        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"), \
                mock.patch.object(build, "staged_macos_apps",
                                  return_value=["CubicSDR.app"]), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=proc) as run:
            with self.assertRaises(SystemExit):
                build.verify_macos_codesign()
        run.assert_called_once()
        self.assertIn("--strict", run.call_args[0][0])

    def test_valid_signature_passes(self):
        from unittest import mock
        proc = mock.Mock()
        proc.returncode = 0
        proc.stderr = ""
        with mock.patch.object(build.platform, "system",
                               return_value="Darwin"), \
                mock.patch.object(build, "staged_macos_apps",
                                  return_value=["CubicSDR.app"]), \
                mock.patch.object(build.subprocess, "run",
                                  return_value=proc) as run:
            build.verify_macos_codesign()
        run.assert_called_once()


class SoapySkipTests(unittest.TestCase):
    def test_off_macos_skips_on_stamp(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "soapy")
            with mock.patch.object(build.platform, "system",
                                   return_value="Linux"), \
                    mock.patch.object(build, "run") as run:
                build.build_soapy(prefix, "Release", 2)
            run.assert_not_called()

    def test_macos_rebuilds_when_install_incomplete(self):
        from unittest import mock
        with tempfile.TemporaryDirectory() as prefix:
            build.mark_done(prefix, "soapy")
            with mock.patch.object(build.platform, "system",
                                   return_value="Darwin"), \
                    mock.patch.object(build, "run") as run:
                build.build_soapy(prefix, "Release", 2)
            self.assertTrue(run.called)


if __name__ == "__main__":
    unittest.main()
