#!/usr/bin/env python3
"""Unit tests for sudo-free Podman/venv bootstrap and runtime resolution in cirque_tests.sh."""

import os
import shutil
import stat
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
CIRQUE_TESTS_SH = REPO_ROOT / "scripts" / "tests" / "cirque_tests.sh"


BASH_BIN = shutil.which("bash") or "/bin/bash"


def _write_executable(path: Path, content: str) -> None:
    path.write_text(content, encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def _make_isolated_bin(tmp_dir: Path, extra_cmds: tuple[str, ...] = ()) -> Path:
    """Creates a minimal PATH directory with core shell utilities for deterministic tests."""
    bin_dir = tmp_dir / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    core_cmds = (
        "awk",
        "basename",
        "bash",
        "cat",
        "chmod",
        "dirname",
        "env",
        "git",
        "mkdir",
        "mktemp",
        "sed",
        "shasum",
    ) + extra_cmds
    for cmd in core_cmds:
        resolved = shutil.which(cmd)
        if resolved:
            target = bin_dir / cmd
            if not target.exists():
                target.symlink_to(resolved)
    return bin_dir


class TestCirqueTestsSh(unittest.TestCase):
    def _run_sourced(self, script: str, env: dict[str, str], check: bool = True) -> subprocess.CompletedProcess:
        cmd = [BASH_BIN, "-c", f'source "{CIRQUE_TESTS_SH}"\n{script}']
        return subprocess.run(cmd, env=env, text=True, capture_output=True, check=check)

    def test_bash_syntax(self):
        res = subprocess.run([BASH_BIN, "-n", str(CIRQUE_TESTS_SH)], text=True, capture_output=True)
        self.assertEqual(res.returncode, 0, res.stderr)

    def test_should_use_venv_matrix(self):
        cases = [
            ("0", "docker", "docker", {}, 1),
            ("0", "podman", "podman", {}, 0),
            ("0", "auto", "podman", {}, 0),
            ("1000", "docker", "docker", {}, 0),
            ("1000", "podman", "podman", {}, 0),
            ("0", "docker", "docker", {"CIRQUE_USE_VENV": "1"}, 0),
            ("0", "docker", "docker", {"VIRTUAL_ENV": "/tmp/existing-venv"}, 0),
            ("1000", "docker", "docker", {"CIRQUE_USE_VENV": "0"}, 1),
        ]
        for uid, runtime, cli, extra_env, expected_rc in cases:
            with self.subTest(uid=uid, runtime=runtime, cli=cli, extra_env=extra_env), tempfile.TemporaryDirectory() as tmp:
                tmp_path = Path(tmp)
                bin_dir = _make_isolated_bin(tmp_path)
                _write_executable(
                    bin_dir / "id",
                    f'#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "{uid}"; else /usr/bin/id "$@"; fi\n',
                )
                env = {
                    "PATH": str(bin_dir),
                    "HOME": str(tmp_path / "home"),
                    "CIRQUE_CONTAINER_RUNTIME": runtime,
                    "CONTAINER_CLI": cli,
                }
                env.update(extra_env)
                res = self._run_sourced("__cirquetest_should_use_venv", env=env, check=False)
                self.assertEqual(res.returncode, expected_rc, res.stderr)

    def test_auto_runtime_checks_docker_daemon_reachability(self):
        # (a) docker reachable + podman present -> docker
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            _write_executable(bin_dir / "docker", '#!/usr/bin/env bash\n[[ "$1" = "info" ]] && exit 0\nexit 1\n')
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
            env = {"PATH": str(bin_dir), "HOME": str(tmp_path / "home")}
            res = self._run_sourced('printf "%s" "$CONTAINER_CLI"', env=env)
            self.assertEqual(res.stdout, "docker")

        # (b) docker unreachable + podman present -> podman
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            _write_executable(bin_dir / "docker", '#!/usr/bin/env bash\nexit 1\n')
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
            env = {"PATH": str(bin_dir), "HOME": str(tmp_path / "home")}
            res = self._run_sourced('printf "%s" "$CONTAINER_CLI"', env=env)
            self.assertEqual(res.stdout, "podman")

        # (c) docker missing + podman present -> podman
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
            env = {"PATH": str(bin_dir), "HOME": str(tmp_path / "home")}
            res = self._run_sourced('printf "%s" "$CONTAINER_CLI"', env=env)
            self.assertEqual(res.stdout, "podman")

        # (d) docker unreachable + podman absent -> docker
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            _write_executable(bin_dir / "docker", '#!/usr/bin/env bash\nexit 1\n')
            env = {"PATH": str(bin_dir), "HOME": str(tmp_path / "home")}
            res = self._run_sourced('printf "%s" "$CONTAINER_CLI"', env=env)
            self.assertEqual(res.stdout, "docker")

        # (e) DOCKER_HOST=*podman* (including mixed case / surrounding whitespace) ->
        # podman without invoking docker info, preserving DOCKER_HOST and exporting CONTAINER_HOST
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            docker_called = tmp_path / "docker_called"
            _write_executable(
                bin_dir / "docker",
                f'#!/usr/bin/env bash\necho "$*" >> "{docker_called}"\nexit 0\n',
            )
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "DOCKER_HOST": "  unix:///tmp/Custom-Podman.sock  ",
            }
            res = self._run_sourced(
                'bash -c \'printf "%s|%s|%s|%s" "$CONTAINER_CLI" "$CIRQUE_CONTAINER_RUNTIME" "${DOCKER_HOST:-}" "${CONTAINER_HOST:-}"\'',
                env=env,
            )
            self.assertEqual(
                res.stdout,
                "podman|podman|unix:///tmp/Custom-Podman.sock|unix:///tmp/Custom-Podman.sock",
            )
            self.assertFalse(docker_called.exists())

        # (f) auto-mode fallback with DOCKER_HOST=unix:///var/run/docker.sock and failing docker info ->
        # switches to podman runtime and resolves rootless Podman socket (leaving CONTAINER_HOST unset)
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            _write_executable(bin_dir / "docker", "#!/usr/bin/env bash\nexit 1\n")
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 0\n")
            probe = (
                'bash -c \'printf "%s|%s|%s|%s" '
                '"$CONTAINER_CLI" "$CIRQUE_CONTAINER_RUNTIME" "${DOCKER_HOST:-}" "${CONTAINER_HOST:-}"\''
            )
            env_fallback = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "XDG_RUNTIME_DIR": "/tmp/xdg-fallback",
                "DOCKER_HOST": "unix:///var/run/docker.sock",
            }
            res = self._run_sourced(probe, env=env_fallback)
            self.assertEqual(
                res.stdout,
                "podman|podman|unix:///tmp/xdg-fallback/podman/podman.sock|",
            )

            # Same fallback with CIRQUE_PODMAN_SOCKET configured -> uses CIRQUE_PODMAN_SOCKET and exports CONTAINER_HOST.
            env_fallback_sock = dict(
                env_fallback,
                CIRQUE_PODMAN_SOCKET="/tmp/custom-fallback-podman.sock",
            )
            res = self._run_sourced(probe, env=env_fallback_sock)
            self.assertEqual(
                res.stdout,
                "podman|podman|unix:///tmp/custom-fallback-podman.sock|unix:///tmp/custom-fallback-podman.sock",
            )

    def test_docker_host_auto_resolution_for_podman(self):
        probe = 'bash -c \'printf "%s|%s" "${DOCKER_HOST:-}" "${CONTAINER_HOST:-}"\''
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))

            # 1. Uses XDG_RUNTIME_DIR when DOCKER_HOST is unset; CONTAINER_HOST stays unset.
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
            }
            res = self._run_sourced(probe, env=env)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            # 2. Falls back to /run/user/$(id -u)/podman/podman.sock when XDG_RUNTIME_DIR is unset; CONTAINER_HOST stays unset.
            default_uid_sock = f"unix:///run/user/{os.getuid()}/podman/podman.sock"
            env_no_xdg = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
            }
            res = self._run_sourced(probe, env=env_no_xdg)
            self.assertEqual(res.stdout, f"{default_uid_sock}|")

            # 3. Leaves CONTAINER_HOST unset when CIRQUE_PODMAN_SOCKET or pre-set DOCKER_HOST equals the default socket.
            env_default_sock_raw = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                "CIRQUE_PODMAN_SOCKET": "/tmp/xdg-test/podman/podman.sock",
            }
            res = self._run_sourced(probe, env=env_default_sock_raw)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            env_default_docker_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                "DOCKER_HOST": "unix:///tmp/xdg-test/podman/podman.sock",
            }
            res = self._run_sourced(probe, env=env_default_docker_host)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            # 4. Respects custom CIRQUE_PODMAN_SOCKET (raw path and unix:// URI) and exports CONTAINER_HOST.
            env_sock_raw = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "/tmp/custom-podman.sock",
            }
            res = self._run_sourced(probe, env=env_sock_raw)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman.sock|unix:///tmp/custom-podman.sock")

            env_sock_uri = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "unix:///tmp/custom-podman-uri.sock",
            }
            res = self._run_sourced(probe, env=env_sock_uri)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman-uri.sock|unix:///tmp/custom-podman-uri.sock")

            # 4b. CIRQUE_PODMAN_SOCKET takes precedence over DOCKER_HOST (both podman and non-podman values).
            for preset_docker_host in (
                "unix:///tmp/Already-Set-PODMAN.sock",
                "unix:///tmp/already-set.sock",
            ):
                env_precedence = {
                    "PATH": str(bin_dir),
                    "HOME": str(tmp_path / "home"),
                    "CIRQUE_CONTAINER_RUNTIME": "podman",
                    "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                    "DOCKER_HOST": preset_docker_host,
                    "CIRQUE_PODMAN_SOCKET": "/tmp/override-podman.sock",
                }
                res = self._run_sourced(probe, env=env_precedence)
                self.assertEqual(
                    res.stdout,
                    "unix:///tmp/override-podman.sock|unix:///tmp/override-podman.sock",
                )

                env_precedence_default = dict(
                    env_precedence,
                    CIRQUE_PODMAN_SOCKET="/tmp/xdg-test/podman/podman.sock",
                )
                res = self._run_sourced(probe, env=env_precedence_default)
                self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            # 5. Ignores non-podman DOCKER_HOST (aligning with Cirque's create_container_client)
            # and falls back to the default rootless Podman socket with CONTAINER_HOST unset.
            env_non_podman_docker_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                "DOCKER_HOST": "unix:///tmp/already-set.sock",
            }
            res = self._run_sourced(probe, env=env_non_podman_docker_host)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            # 5b. Preserves custom *podman* DOCKER_HOST (lowercase and mixed-case) when CIRQUE_PODMAN_SOCKET is unset.
            for custom_podman_host in (
                "unix:///tmp/already-set-podman.sock",
                "unix:///tmp/Already-Set-PODMAN.sock",
            ):
                env_existing_podman = {
                    "PATH": str(bin_dir),
                    "HOME": str(tmp_path / "home"),
                    "CIRQUE_CONTAINER_RUNTIME": "podman",
                    "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                    "DOCKER_HOST": custom_podman_host,
                }
                res = self._run_sourced(probe, env=env_existing_podman)
                self.assertEqual(res.stdout, f"{custom_podman_host}|{custom_podman_host}")

            # 6. Preserves existing CONTAINER_HOST when already set in env (both custom and default sockets),
            # warning on stderr only when it differs from the resolved DOCKER_HOST.
            env_existing_container_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "/tmp/custom-podman.sock",
                "CONTAINER_HOST": "unix:///tmp/explicit-container-host.sock",
            }
            res = self._run_sourced(probe, env=env_existing_container_host)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman.sock|unix:///tmp/explicit-container-host.sock")
            self.assertIn("WARNING: CONTAINER_HOST", res.stderr)
            self.assertIn("unix:///tmp/explicit-container-host.sock", res.stderr)
            self.assertIn("unix:///tmp/custom-podman.sock", res.stderr)

            env_default_with_explicit_container_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                "CONTAINER_HOST": "unix:///tmp/explicit-container-host.sock",
            }
            res = self._run_sourced(probe, env=env_default_with_explicit_container_host)
            self.assertEqual(
                res.stdout,
                "unix:///tmp/xdg-test/podman/podman.sock|unix:///tmp/explicit-container-host.sock",
            )
            self.assertIn("WARNING: CONTAINER_HOST", res.stderr)
            self.assertIn("unix:///tmp/explicit-container-host.sock", res.stderr)
            self.assertIn("unix:///tmp/xdg-test/podman/podman.sock", res.stderr)

            env_matching_custom_container_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "/tmp/custom-podman.sock",
                "CONTAINER_HOST": "unix:///tmp/custom-podman.sock",
            }
            res = self._run_sourced(probe, env=env_matching_custom_container_host)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman.sock|unix:///tmp/custom-podman.sock")
            self.assertEqual(res.stderr, "")

            env_matching_default_container_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
                "CONTAINER_HOST": "unix:///tmp/xdg-test/podman/podman.sock",
            }
            res = self._run_sourced(probe, env=env_matching_default_container_host)
            self.assertEqual(
                res.stdout,
                "unix:///tmp/xdg-test/podman/podman.sock|unix:///tmp/xdg-test/podman/podman.sock",
            )
            self.assertEqual(res.stderr, "")

            # 6b. Handles whitespace-only CIRQUE_PODMAN_SOCKET / XDG_RUNTIME_DIR / CONTAINER_HOST
            # and trailing slashes cleanly.
            env_whitespace = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "   \t  ",
                "XDG_RUNTIME_DIR": "   \t  ",
            }
            res = self._run_sourced(probe, env=env_whitespace)
            self.assertEqual(res.stdout, f"{default_uid_sock}|")

            env_whitespace_container_host = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "/tmp/custom-podman.sock",
                "CONTAINER_HOST": "   \t  ",
            }
            res = self._run_sourced(probe, env=env_whitespace_container_host)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman.sock|unix:///tmp/custom-podman.sock")
            self.assertEqual(res.stderr, "")

            env_trailing_slashes = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "  /tmp/xdg-test///  ",
            }
            res = self._run_sourced(probe, env=env_trailing_slashes)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock|")

            env_root_xdg = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/",
            }
            res = self._run_sourced(probe, env=env_root_xdg)
            self.assertEqual(res.stdout, "unix:///podman/podman.sock|")

            # 7. Leaves DOCKER_HOST and CONTAINER_HOST untouched for docker runtime and unsets scratch vars on all paths.
            env_docker = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "docker",
                "DOCKER_HOST": "unix:///tmp/already-set.sock",
            }
            res = self._run_sourced(probe, env=env_docker)
            self.assertEqual(res.stdout, "unix:///tmp/already-set.sock|")

            scratch_probe = (
                'printf "%s|%s|%s|%s|%s" '
                '"${_cirquetest_trimmed_docker_host+SET}" '
                '"${_cirquetest_default_xdg+SET}" '
                '"${_cirquetest_default_podman_socket+SET}" '
                '"${_cirquetest_podman_socket+SET}" '
                '"${_cirquetest_trimmed_container_host+SET}"'
            )
            for check_env in (env, env_existing_container_host, env_docker):
                res = self._run_sourced(scratch_probe, env=check_env)
                self.assertEqual(res.stdout, "||||")

    def test_cirque_venv_bin_prepended_to_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))
            venv_dir = tmp_path / "venv"
            (venv_dir / "bin").mkdir(parents=True)
            _write_executable(venv_dir / "bin" / "python3", "#!/usr/bin/env bash\nexit 0\n")

            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_VENV": str(venv_dir),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
            }
            res = self._run_sourced('printf "%s" "$PATH"', env=env)
            self.assertEqual(res.stdout.split(":")[0], str(venv_dir / "bin"))

            env_disabled = dict(env, CIRQUE_USE_VENV="0")
            res_disabled = self._run_sourced('printf "%s" "$PATH"', env=env_disabled)
            self.assertNotIn(str(venv_dir / "bin"), res_disabled.stdout.split(":"))

    def test_sudo_free_bootstrap_python_without_xvnc_or_sudo(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            log_file = tmp_path / "calls.log"
            venv_dir = tmp_path / "cirque-venv"

            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "1000"; else /usr/bin/id "$@"; fi\n',
            )
            _write_executable(bin_dir / "socat", "#!/usr/bin/env bash\nexit 0\n")
            _write_executable(
                bin_dir / "sudo",
                '#!/usr/bin/env bash\necho "sudo must not be called: $*" >&2\nexit 99\n',
            )
            _write_executable(
                bin_dir / "make",
                '#!/usr/bin/env bash\necho "make must not be called in venv mode: $*" >&2\nexit 98\n',
            )
            _write_executable(
                bin_dir / "python3",
                f"""#!/usr/bin/env bash
set -euo pipefail
echo "sys_python|$*" >> "{log_file}"
if [[ "$1" = "-m" && "$2" = "venv" ]]; then
    target="${{@: -1}}"
    mkdir -p "$target/bin"
    cat > "$target/bin/python3" <<'INNER'
#!/usr/bin/env bash
echo "venv_python|cwd=$(pwd)|NO_GRPC=${{NO_GRPC:-}}|PYTHONNOUSERSITE=${{PYTHONNOUSERSITE:-}}|$*" >> "{log_file}"
exit 0
INNER
    chmod +x "$target/bin/python3"
fi
""",
            )

            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_VENV": str(venv_dir),
            }
            res = self._run_sourced('__cirquetest_bootstrap_python && printf "PATH_HEAD=%s\\n" "${PATH%%:*}"', env=env)
            self.assertIn("WARNING: 'Xvnc' not found", res.stderr)
            self.assertIn(f"PATH_HEAD={venv_dir / 'bin'}", res.stdout)

            calls = log_file.read_text(encoding="utf-8").splitlines()
            self.assertEqual(calls[0], f"sys_python|-m venv --system-site-packages {venv_dir}")
            self.assertIn(
                "venv_python|",
                calls[1],
            )
            self.assertIn("PYTHONNOUSERSITE=1|-m pip install pycodestyle==2.5.0 wheel setuptools<82", calls[1])
            self.assertEqual(
                os.path.realpath(calls[2].split("|")[1].removeprefix("cwd=")),
                os.path.realpath(REPO_ROOT / "third_party" / "cirque" / "repo"),
            )
            self.assertIn("|NO_GRPC=1|PYTHONNOUSERSITE=1|-m pip install --no-deps --no-build-isolation -e .", calls[2])
            self.assertIn("|NO_GRPC=|PYTHONNOUSERSITE=1|-m pip install -r ", calls[3])
            req_path = calls[3].split("-m pip install -r ", 1)[1]
            self.assertEqual(
                os.path.realpath(req_path),
                os.path.realpath(REPO_ROOT / "third_party" / "cirque" / "repo" / "requirements_nogrpc.txt"),
            )

    def test_sudo_free_bootstrap_python_fails_when_socat_missing(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            python_marker = tmp_path / "python_called"
            venv_dir = tmp_path / "cirque-venv"
            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "1000"; else /usr/bin/id "$@"; fi\n',
            )
            _write_executable(
                bin_dir / "python3",
                f'#!/usr/bin/env bash\necho "$*" >> "{python_marker}"\nexit 0\n',
            )
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_VENV": str(venv_dir),
            }
            res = self._run_sourced("__cirquetest_bootstrap_python", env=env, check=False)
            self.assertEqual(res.returncode, 1)
            self.assertIn("ERROR: 'socat' is required", res.stderr)
            self.assertFalse(python_marker.exists())
            self.assertFalse(venv_dir.exists())

    def test_rootful_docker_bootstrap_python_preserves_legacy_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            log_file = tmp_path / "calls.log"
            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "0"; else /usr/bin/id "$@"; fi\n',
            )
            _write_executable(
                bin_dir / "pip3",
                f'#!/usr/bin/env bash\necho "pip3|cwd=$(pwd)|$*" >> "{log_file}"\n',
            )
            _write_executable(
                bin_dir / "make",
                f'#!/usr/bin/env bash\necho "make|cwd=$(pwd)|$*" >> "{log_file}"\n',
            )
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "docker",
                "CONTAINER_CLI": "docker",
            }
            res = self._run_sourced("__cirquetest_bootstrap_python", env=env)
            self.assertEqual(res.returncode, 0, res.stderr)
            cirque_repo = REPO_ROOT / "third_party" / "cirque" / "repo"
            self.assertEqual(
                log_file.read_text(encoding="utf-8").splitlines(),
                [
                    f"pip3|cwd={cirque_repo}|install --break-system-packages pycodestyle==2.5.0 wheel",
                    f"make|cwd={cirque_repo}|NO_GRPC=1 CONTAINER_CLI=docker install -j",
                    f"pip3|cwd={cirque_repo}|install --break-system-packages -r requirements_nogrpc.txt",
                ],
            )

    def test_podman_storage_conf_fallback_preserves_roots_from_podman_info(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            home_dir = tmp_path / "home"
            conf_dir = home_dir / ".config" / "containers"
            conf_dir.mkdir(parents=True)
            user_conf = conf_dir / "storage.conf"
            original_user_conf = '[storage]\ndriver = "vfs"\n'
            user_conf.write_text(original_user_conf, encoding="utf-8")

            subuid_file = tmp_path / "subuid"
            subuid_file.write_text("testuser:100000:65536\n", encoding="utf-8")
            log_dir = tmp_path / "logs"

            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "1000"; elif [[ "$1" = "-un" ]]; then echo "testuser"; else /usr/bin/id "$@"; fi\n',
            )
            _write_executable(
                bin_dir / "podman",
                '#!/usr/bin/env bash\nif [[ "$1" = "info" ]]; then echo "overlay|/var/tmp/graphroot|/var/tmp/runroot"; exit 0; fi\nexit 1\n',
            )

            env = {
                "PATH": str(bin_dir),
                "HOME": str(home_dir),
                "LOG_DIR": str(log_dir),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CONTAINER_CLI": "podman",
                "CIRQUE_SUBUID_FILE": str(subuid_file),
                "CIRQUE_SYS_STORAGE_CONF": str(tmp_path / "missing-sys-storage.conf"),
            }
            res = self._run_sourced('printf "%s" "${CONTAINERS_STORAGE_CONF:-}"', env=env)
            generated_path = Path(res.stdout)
            self.assertTrue(generated_path.is_file(), f"missing generated storage.conf: {res.stdout}")
            self.assertNotEqual(generated_path.resolve(), user_conf.resolve())
            self.assertEqual(user_conf.read_text(encoding="utf-8"), original_user_conf)

            content = generated_path.read_text(encoding="utf-8")
            self.assertIn('driver = "overlay"', content)
            self.assertIn('graphroot = "/var/tmp/graphroot"', content)
            self.assertIn('runroot = "/var/tmp/runroot"', content)
            self.assertIn('ignore_chown_errors = "true"', content)
            self.assertIn('[storage.options.overlay]', content)

    def test_podman_storage_conf_fallback_reads_user_conf_when_podman_info_unavailable(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            home_dir = tmp_path / "home"
            conf_dir = home_dir / ".config" / "containers"
            conf_dir.mkdir(parents=True)
            user_conf = conf_dir / "storage.conf"
            original_user_conf = (
                '[storage]\n'
                'driver = "overlay"\n'
                'graphroot = "/custom/graph"\n'
                'runroot = "/custom/run"\n'
            )
            user_conf.write_text(original_user_conf, encoding="utf-8")

            subuid_file = tmp_path / "subuid"
            subuid_file.write_text("1000:100000:65536\n", encoding="utf-8")

            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "1000"; elif [[ "$1" = "-un" ]]; then echo "testuser"; else /usr/bin/id "$@"; fi\n',
            )
            _write_executable(bin_dir / "podman", "#!/usr/bin/env bash\nexit 1\n")

            env = {
                "PATH": str(bin_dir),
                "HOME": str(home_dir),
                "LOG_DIR": str(tmp_path / "logs"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CONTAINER_CLI": "podman",
                "CIRQUE_SUBUID_FILE": str(subuid_file),
                "CIRQUE_SYS_STORAGE_CONF": str(tmp_path / "missing-sys-storage.conf"),
            }
            res = self._run_sourced('printf "%s" "${CONTAINERS_STORAGE_CONF:-}"', env=env)
            content = Path(res.stdout).read_text(encoding="utf-8")
            self.assertEqual(user_conf.read_text(encoding="utf-8"), original_user_conf)
            self.assertIn('driver = "overlay"', content)
            self.assertIn('graphroot = "/custom/graph"', content)
            self.assertIn('runroot = "/custom/run"', content)
            self.assertIn('ignore_chown_errors = "true"', content)

    def test_podman_storage_conf_fallback_skip_conditions(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path)
            home_dir = tmp_path / "home"
            conf_dir = home_dir / ".config" / "containers"
            conf_dir.mkdir(parents=True)

            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "${TEST_UID:-1000}"; elif [[ "$1" = "-un" ]]; then echo "testuser"; else /usr/bin/id "$@"; fi\n',
            )

            subuid_small = tmp_path / "subuid_small"
            subuid_small.write_text("testuser:100000:65536\n", encoding="utf-8")
            subuid_large = tmp_path / "subuid_large"
            subuid_large.write_text("testuser:100000:131072\n", encoding="utf-8")

            base_env = {
                "PATH": str(bin_dir),
                "HOME": str(home_dir),
                "LOG_DIR": str(tmp_path / "logs"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CONTAINER_CLI": "podman",
                "CIRQUE_SUBUID_FILE": str(subuid_small),
                "CIRQUE_SYS_STORAGE_CONF": str(tmp_path / "missing-sys-storage.conf"),
            }

            # 1. Skipped when subuid range >= 100000.
            res = self._run_sourced(
                'printf "%s" "${CONTAINERS_STORAGE_CONF:-}"',
                env=dict(base_env, CIRQUE_SUBUID_FILE=str(subuid_large)),
            )
            self.assertEqual(res.stdout, "")

            # 2. Preserved when CONTAINERS_STORAGE_CONF is already set.
            res = self._run_sourced(
                'printf "%s" "${CONTAINERS_STORAGE_CONF:-}"',
                env=dict(base_env, CONTAINERS_STORAGE_CONF="/tmp/preset-storage.conf"),
            )
            self.assertEqual(res.stdout, "/tmp/preset-storage.conf")

            # 3. Skipped when uid == 0.
            res = self._run_sourced(
                'printf "%s" "${CONTAINERS_STORAGE_CONF:-}"',
                env=dict(base_env, TEST_UID="0"),
            )
            self.assertEqual(res.stdout, "")

            # 4. Skipped for docker runtime.
            res = self._run_sourced(
                'printf "%s" "${CONTAINERS_STORAGE_CONF:-}"',
                env=dict(base_env, CIRQUE_CONTAINER_RUNTIME="docker", CONTAINER_CLI="docker"),
            )
            self.assertEqual(res.stdout, "")

            # 5. Skipped when existing user storage.conf already sets ignore_chown_errors = "true".
            (conf_dir / "storage.conf").write_text(
                '[storage]\ndriver = "overlay"\n[storage.options]\nignore_chown_errors = "true"\n',
                encoding="utf-8",
            )
            res = self._run_sourced('printf "%s" "${CONTAINERS_STORAGE_CONF:-}"', env=base_env)
            self.assertEqual(res.stdout, "")

    def test_ensure_image_separates_inspect_and_logs_pull_stderr_on_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id", "rm"))
            calls_log = tmp_path / "podman_calls.log"
            _write_executable(
                bin_dir / "podman",
                f"""#!/usr/bin/env bash
echo "$*" >> "{calls_log}"
if [[ "$1" = "image" && "$2" = "inspect" ]]; then
    if [[ "$3" = "cached:1" ]]; then
        echo '[{{"Id":"abc"}}]'
        exit 0
    fi
    echo "Error: no such image" >&2
    exit 1
fi
if [[ "$1" = "pull" ]]; then
    if [[ "$2" = "ok:1" ]]; then
        echo "Pulled ok:1"
        exit 0
    fi
    echo "Error: lchown /usr/bin/foo: invalid argument (UID 71663)" >&2
    exit 125
fi
exit 0
""",
            )
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "LOG_DIR": str(tmp_path / "logs"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CONTAINER_CLI": "podman",
                "CONTAINERS_STORAGE_CONF": str(tmp_path / "storage.conf"),
            }

            # 1. Inspect hit skips pull and suppresses inspect output.
            res_cached = self._run_sourced('__cirquetest_ensure_image "cached:1"', env=env)
            self.assertEqual(res_cached.stdout, "")
            self.assertEqual(res_cached.stderr, "")

            # 2. Inspect miss + pull success stays quiet.
            res_ok = self._run_sourced('__cirquetest_ensure_image "ok:1"', env=env)
            self.assertEqual(res_ok.stdout, "")
            self.assertEqual(res_ok.stderr, "")

            # 3. Inspect miss + pull failure logs pull stderr instead of swallowing it.
            res_fail = self._run_sourced('__cirquetest_ensure_image "bad:1"', env=env, check=False)
            self.assertNotEqual(res_fail.returncode, 0)
            self.assertIn("WARNING: failed to pull bad:1:", res_fail.stderr)
            self.assertIn("lchown /usr/bin/foo: invalid argument (UID 71663)", res_fail.stderr)

            calls = calls_log.read_text(encoding="utf-8").splitlines()
            self.assertEqual(
                calls,
                [
                    "image inspect cached:1",
                    "image inspect ok:1",
                    "pull ok:1",
                    "image inspect bad:1",
                    "pull bad:1",
                ],
            )

    def test_build_sh_omits_cache_from_for_podman(self):
        build_sh = REPO_ROOT / "integrations" / "docker" / "build.sh"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(
                tmp_path, extra_cmds=("find", "head", "sort", "uname")
            )
            calls_log = tmp_path / "cli_calls.log"
            for cli in ("podman", "docker"):
                _write_executable(
                    bin_dir / cli,
                    f"""#!/usr/bin/env bash
echo "{cli}|$*" >> "{calls_log}"
if [[ "$1" = "image" && "$2" = "inspect" ]]; then
    exit 1
fi
if [[ "$1" = "pull" ]]; then
    if [[ "$*" == *":1"* ]]; then
        exit 0
    fi
    exit 1
fi
exit 0
""",
                )

            img_dir = tmp_path / "images" / "stage-2" / "test-img"
            img_dir.mkdir(parents=True)
            (img_dir / "Dockerfile").write_text("FROM ubuntu:24.04\n", encoding="utf-8")
            (img_dir / "version").write_text("2\n", encoding="utf-8")
            (img_dir / "build.sh").symlink_to(build_sh)

            base_env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "DOCKER_BUILD_PLATFORM": "linux/amd64",
            }
            subprocess.run(
                [str(img_dir / "build.sh"), "--cache-from", "ghcr.io/project-chip/test-img:2",
                 "--cache-from=ghcr.io/project-chip/test-img:1"],
                env=dict(base_env, CONTAINER_CLI="podman"),
                check=True,
                capture_output=True,
                text=True,
            )
            subprocess.run(
                [str(img_dir / "build.sh"), "--cache-from", "ghcr.io/project-chip/test-img:2"],
                env=dict(base_env, CONTAINER_CLI="docker"),
                check=True,
                capture_output=True,
                text=True,
            )

            build_lines = [
                line for line in calls_log.read_text(encoding="utf-8").splitlines()
                if "|build " in line
            ]
            self.assertEqual(len(build_lines), 2)
            self.assertTrue(build_lines[0].startswith("podman|build "))
            self.assertNotIn("--cache-from", build_lines[0])
            self.assertTrue(build_lines[1].startswith("docker|build "))
            self.assertIn("--cache-from ghcr.io/project-chip/test-img:2", build_lines[1])

    def test_cirque_workflow_triggers_and_runtime_config(self):
        workflow_path = REPO_ROOT / ".github" / "workflows" / "cirque.yaml"
        content = workflow_path.read_text(encoding="utf-8")
        try:
            import yaml
        except ImportError:
            yaml = None

        if yaml is not None:
            workflow = yaml.safe_load(content)
            triggers = workflow.get("on", workflow.get(True))
            self.assertIsInstance(triggers, dict)
            self.assertNotIn("pull_request", triggers)
            self.assertIn("workflow_dispatch", triggers)
            branches = triggers.get("push", {}).get("branches", [])
            self.assertIn("master", branches)
            self.assertIn("v*-branch", branches)

            jobs = workflow["jobs"]
            self.assertNotIn("cirque_podman", jobs)

            cirque_env = jobs["cirque"].get("env", {})
            self.assertEqual(
                cirque_env.get("CIRQUE_CONTAINER_RUNTIME"), "podman"
            )
            self.assertEqual(cirque_env.get("CONTAINER_CLI"), "podman")

            cirque_steps = [
                step for step in jobs["cirque"].get("steps", [])
                if isinstance(step, dict)
            ]
            cirque_step_names = [step.get("name") for step in cirque_steps]
            extract_name = "Extract Linux Cirque binaries"
            act_name = "Build Binaries (Local ACT fallback)"
            run_name = "Run Tests (Rootless Podman)"
            self.assertIn(extract_name, cirque_step_names)
            self.assertIn(act_name, cirque_step_names)
            self.assertIn(run_name, cirque_step_names)
            extract_idx = cirque_step_names.index(extract_name)
            act_idx = cirque_step_names.index(act_name)
            run_idx = cirque_step_names.index(run_name)
            self.assertLess(extract_idx, act_idx)
            self.assertLess(act_idx, run_idx)
            self.assertEqual(
                cirque_steps[extract_idx].get("if"), "${{ !env.ACT }}"
            )
            act_step = cirque_steps[act_idx]
            self.assertEqual(act_step.get("if"), "${{ env.ACT }}")
            act_run = act_step.get("run", "")
            build_image = jobs["cirque_build_linux"]["container"]["image"]
            self.assertIn(build_image, act_run)
            self.assertIn("--userns=keep-id", act_run)
            self.assertIn(
                "/tmp/cirque-linux-artifacts/cirque-linux-*.tar", act_run
            )
            self.assertIn("scripts/build/gn_gen_cirque.sh", act_run)
            self.assertIn("matter-controller-wheels/*.whl", act_run)
            self.assertIn("matter_testing-*.whl", act_run)
            for expected_bin in (
                "out/debug/linux_x64_gcc/chip-echo-requester",
                "out/debug/linux_x64_gcc/chip-echo-responder",
                "out/debug/linux_x64_gcc/chip-im-initiator",
                "out/debug/linux_x64_gcc/chip-im-responder",
                "out/debug/lit_icd/lit-icd-app",
                "out/debug/standalone/chip-all-clusters-app",
                "out/debug/tv-app/chip-tv-app",
                "out/debug/tv-casting-app/chip-tv-casting-app",
            ):
                self.assertIn(expected_bin, act_run)
            act_syntax = subprocess.run(
                [BASH_BIN, "-n"], input=act_run, text=True, capture_output=True
            )
            self.assertEqual(act_syntax.returncode, 0, act_syntax.stderr)

            android_steps = {
                step.get("name"): step.get("run", "")
                for step in jobs["cirque_android"].get("steps", [])
                if isinstance(step, dict)
            }
            for step_name in ("Cirque Bootstrap", "Run Tests"):
                step_run = android_steps.get(step_name, "")
                self.assertIn("CIRQUE_CONTAINER_RUNTIME=docker", step_run)
                self.assertIn("CONTAINER_CLI=docker", step_run)
        else:
            self.assertNotIn("\n    pull_request:\n", content)
            self.assertIn("\n    workflow_dispatch:\n", content)
            self.assertIn("\n            - master\n", content)
            self.assertIn("\n            - 'v*-branch'\n", content)
            self.assertNotIn("\n    cirque_podman:\n", content)

            cirque_section = content.split("\n    cirque:\n", 1)[1].split(
                "\n    cirque_android_apks:\n", 1
            )[0]
            self.assertIn("CIRQUE_CONTAINER_RUNTIME: podman", cirque_section)
            self.assertIn("CONTAINER_CLI: podman", cirque_section)
            extract_marker = "- name: Extract Linux Cirque binaries\n"
            act_marker = (
                "- name: Build Binaries (Local ACT fallback)\n"
                "              if: ${{ env.ACT }}\n"
            )
            run_marker = "- name: Run Tests (Rootless Podman)\n"
            self.assertIn(extract_marker, cirque_section)
            self.assertIn(act_marker, cirque_section)
            self.assertIn(run_marker, cirque_section)
            self.assertLess(
                cirque_section.index(extract_marker),
                cirque_section.index(act_marker),
            )
            self.assertLess(
                cirque_section.index(act_marker),
                cirque_section.index(run_marker),
            )

            android_section = content.split("\n    cirque_android:\n", 1)[1]
            self.assertGreaterEqual(
                android_section.count("CIRQUE_CONTAINER_RUNTIME=docker"), 2
            )
            self.assertGreaterEqual(
                android_section.count("CONTAINER_CLI=docker"), 2
            )


if __name__ == "__main__":
    unittest.main(verbosity=2)
