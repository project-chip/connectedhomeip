#!/usr/bin/env python3
"""Copyright (c) 2026 Project CHIP Authors

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[3] / "scripts" / "tests" / "cirque_tests.sh"
BASH = shutil.which("bash") or "/bin/bash"
CORE_CMDS = ("awk", "basename", "bash", "cat", "chmod", "dirname", "env", "git", "mkdir", "mktemp", "sed", "shasum")


class TestCirqueTestsSh(unittest.TestCase):
    def _write_exe(self, path: Path, body: str) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(body, encoding="utf-8")
        path.chmod(0o755)

    def _make_env(self, tmp: Path) -> tuple[Path, dict[str, str]]:
        bin_dir, subuid = tmp / "bin", tmp / "subuid_default"
        self._write_exe(bin_dir / "id", '#!/usr/bin/env bash\n[[ $1 = -u ]] && echo "${TEST_UID:-1000}" || echo u\n')
        for cmd in CORE_CMDS:
            if resolved := shutil.which(cmd):
                (bin_dir / cmd).symlink_to(resolved)
        subuid.write_text("u:100000:131072\n", encoding="utf-8")
        return bin_dir, {"PATH": str(bin_dir), "HOME": str(tmp / "home"), "LOG_DIR": str(tmp / "logs"),
                         "CIRQUE_SUBUID_FILE": str(subuid), "CIRQUE_SYS_STORAGE_CONF": str(tmp / "no-sys.conf")}

    def _source(self, script: str, env: dict[str, str]) -> subprocess.CompletedProcess:
        return subprocess.run([BASH, "-c", f'source "{SCRIPT}"\n{script}'],
                              env=env, text=True, capture_output=True, check=True)

    def test_auto_runtime_fallback(self):
        probe = ('bash -c \'printf "%s|%s|%s|%s" '
                 '"$CONTAINER_CLI" "$CIRQUE_CONTAINER_RUNTIME" "${DOCKER_HOST:-}" "${CONTAINER_HOST:-}"\'')
        xdg, cust, fb = "unix:///tmp/x/podman/podman.sock", "unix:///tmp/My-Podman.sock", "unix:///tmp/f.sock"
        for d_rc, has_podman, extra, expected, called in (
            (0, True, {}, "docker|auto||", True),
            (1, True, {"XDG_RUNTIME_DIR": "/tmp/x"}, f"podman|podman|{xdg}|", True),
            (None, True, {"XDG_RUNTIME_DIR": "/tmp/x"}, f"podman|podman|{xdg}|", False),
            (1, False, {}, "docker|auto||", False),
            (0, True, {"DOCKER_HOST": f"  {cust}  "}, f"podman|podman|{cust}|{cust}", False),
            (1, True, {"XDG_RUNTIME_DIR": "/tmp/x", "DOCKER_HOST": "unix:///tmp/d"}, f"podman|podman|{xdg}|", True),
            (1, True, {"DOCKER_HOST": "unix:///tmp/d", "CIRQUE_PODMAN_SOCKET": "/tmp/f.sock"},
             f"podman|podman|{fb}|{fb}", True),
        ):
            with self.subTest(d_rc=d_rc, podman=has_podman, extra=extra), tempfile.TemporaryDirectory() as tmp:
                bin_dir, env = self._make_env(Path(tmp))
                if d_rc is not None:
                    self._write_exe(bin_dir / "docker", f'#!/usr/bin/env bash\necho 1 > "{tmp}/dc"\nexit {d_rc}\n')
                if has_podman:
                    self._write_exe(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
                self.assertEqual(self._source(probe, {**env, **extra}).stdout, expected)
                self.assertEqual((Path(tmp) / "dc").exists(), called)

    def test_podman_socket_precedence(self):
        probe = 'bash -c \'printf "%s|%s" "${DOCKER_HOST:-}" "${CONTAINER_HOST:-}"\''
        xdg, uid_sock = "unix:///tmp/x/podman/podman.sock", "unix:///run/user/1000/podman/podman.sock"
        cust, other, mix = "unix:///tmp/c.sock", "unix:///tmp/o.sock", "unix:///tmp/Set-PODMAN.sock"
        with tempfile.TemporaryDirectory() as tmp:
            _, env = self._make_env(Path(tmp))
            for extra, exp_dh, exp_ch, warn in (
                ({}, uid_sock, "", False),
                ({"XDG_RUNTIME_DIR": " \t ", "CIRQUE_PODMAN_SOCKET": " \t "}, uid_sock, "", False),
                ({"XDG_RUNTIME_DIR": "  /tmp/x///  "}, xdg, "", False),
                ({"XDG_RUNTIME_DIR": "/"}, "unix:///podman/podman.sock", "", False),
                ({"XDG_RUNTIME_DIR": "/tmp/x", "CIRQUE_PODMAN_SOCKET": "/tmp/x/podman/podman.sock"}, xdg, "", False),
                ({"CIRQUE_PODMAN_SOCKET": "/tmp/c.sock", "DOCKER_HOST": mix}, cust, cust, False),
                ({"CIRQUE_PODMAN_SOCKET": cust, "DOCKER_HOST": other}, cust, cust, False),
                ({"XDG_RUNTIME_DIR": "/tmp/x", "DOCKER_HOST": other}, xdg, "", False),
                ({"XDG_RUNTIME_DIR": "/tmp/x", "DOCKER_HOST": mix}, mix, mix, False),
                ({"CIRQUE_PODMAN_SOCKET": "/tmp/c.sock", "CONTAINER_HOST": " \t "}, cust, cust, False),
                ({"CIRQUE_PODMAN_SOCKET": "/tmp/c.sock", "CONTAINER_HOST": cust}, cust, cust, False),
                ({"CIRQUE_PODMAN_SOCKET": "/tmp/c.sock", "CONTAINER_HOST": other}, cust, other, True),
                ({"XDG_RUNTIME_DIR": "/tmp/x", "CONTAINER_HOST": other}, xdg, other, True),
                ({"CIRQUE_CONTAINER_RUNTIME": "docker", "DOCKER_HOST": other}, other, "", False),
            ):
                with self.subTest(extra=extra):
                    res = self._source(probe, {**env, "CIRQUE_CONTAINER_RUNTIME": "podman", **extra})
                    self.assertEqual(res.stdout, f"{exp_dh}|{exp_ch}")
                    self.assertEqual("WARNING: CONTAINER_HOST" in res.stderr, warn, res.stderr)
                    self.assertTrue(not warn or (exp_dh in res.stderr and exp_ch in res.stderr), res.stderr)

    def test_podman_storage_conf_fallback(self):
        probe = 'bash -c \'printf "%s" "${CONTAINERS_STORAGE_CONF:-}"\''
        orig = '[storage]\ndriver = "vfs"\ngraphroot = "/u/g"\nrunroot = "/u/r"\n'
        with tempfile.TemporaryDirectory() as tmp:
            bin_dir, base = self._make_env(Path(tmp))
            user_conf, small = Path(tmp) / "home/.config/containers/storage.conf", Path(tmp) / "subuid_small"
            user_conf.parent.mkdir(parents=True)
            user_conf.write_text(orig, encoding="utf-8")
            env = {**base, "CIRQUE_CONTAINER_RUNTIME": "podman", "CIRQUE_SUBUID_FILE": str(small)}
            for entry, stub, drv, gr, rr in (
                ("u:100000:65536\n", 'echo "overlay|/p/g|/p/r"', "overlay", "/p/g", "/p/r"),
                ("1000:100000:65536\n", "exit 1", "vfs", "/u/g", "/u/r"),
            ):
                with self.subTest(entry=entry.strip()):
                    small.write_text(entry, encoding="utf-8")
                    self._write_exe(bin_dir / "podman", f"#!/usr/bin/env bash\n{stub}\n")
                    out = Path(self._source(probe, env).stdout)
                    self.assertNotEqual(out.resolve(), user_conf.resolve())
                    self.assertEqual(user_conf.read_text(encoding="utf-8"), orig)
                    text = out.read_text(encoding="utf-8")
                    want = (f'driver = "{drv}"', f'graphroot = "{gr}"', f'runroot = "{rr}"',
                            "[storage.options.overlay]", 'ignore_chown_errors = "true"')
                    self.assertTrue(all(tok in text for tok in want), text)
            for extra, expected in (
                ({"CIRQUE_SUBUID_FILE": base["CIRQUE_SUBUID_FILE"]}, ""), ({"TEST_UID": "0"}, ""),
                ({"CONTAINERS_STORAGE_CONF": "/tmp/p"}, "/tmp/p"), ({"CIRQUE_CONTAINER_RUNTIME": "docker"}, ""),
            ):
                with self.subTest(skip=extra):
                    self.assertEqual(self._source(probe, {**env, **extra}).stdout, expected)
            user_conf.write_text(orig + '[storage.options]\nignore_chown_errors = "true"\n', encoding="utf-8")
            self.assertEqual(self._source(probe, env).stdout, "")

    def test_cirque_venv_isolation(self):
        probe = 'rc=0; __cirquetest_should_use_venv || rc=$?; printf "%s|%s|%s" "$rc" "$CIRQUE_VENV" "${PATH%%:*}"'
        with tempfile.TemporaryDirectory() as tmp:
            bin_dir, env = self._make_env(Path(tmp))
            dflt, pw = Path(tmp) / "home/.cache/cirque-venv", Path(tmp) / "pw-venv"
            self._write_exe(dflt / "bin/python3", "#!/usr/bin/env bash\nexit 0\n")
            self._write_exe(pw / "bin/python3", "#!/usr/bin/env bash\nexit 0\n")
            pw_env = {"VIRTUAL_ENV": str(pw), "PATH": f"{pw}/bin:{dflt}/bin:{bin_dir}"}
            for uid, rt, extra, exp_rc, exp_head in (
                ("0", "docker", {}, "1", str(bin_dir)),
                ("0", "docker", pw_env, "1", f"{pw}/bin"),
                ("0", "docker", {"CIRQUE_USE_VENV": "1"}, "0", f"{dflt}/bin"),
                ("0", "podman", {}, "0", f"{dflt}/bin"),
                ("1000", "docker", {}, "0", f"{dflt}/bin"),
                ("1000", "podman", pw_env, "0", f"{dflt}/bin"),
                ("1000", "podman", {**pw_env, "CIRQUE_USE_VENV": "0"}, "1", f"{pw}/bin"),
            ):
                with self.subTest(uid=uid, rt=rt, extra=extra):
                    run_env = {**env, "TEST_UID": uid, "CIRQUE_CONTAINER_RUNTIME": rt, **extra}
                    self.assertEqual(self._source(probe, run_env).stdout, f"{exp_rc}|{dflt}|{exp_head}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
