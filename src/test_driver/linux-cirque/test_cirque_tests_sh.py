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
            with self.subTest(uid=uid, runtime=runtime, cli=cli, extra_env=extra_env):
                with tempfile.TemporaryDirectory() as tmp:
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

    def test_docker_host_auto_resolution_for_podman(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = _make_isolated_bin(tmp_path, extra_cmds=("id",))

            # 1. Uses XDG_RUNTIME_DIR when DOCKER_HOST is unset.
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "XDG_RUNTIME_DIR": "/tmp/xdg-test",
            }
            res = self._run_sourced('printf "%s" "${DOCKER_HOST:-}"', env=env)
            self.assertEqual(res.stdout, "unix:///tmp/xdg-test/podman/podman.sock")

            # 2. Falls back to /run/user/$(id -u)/podman/podman.sock when XDG_RUNTIME_DIR is unset.
            env_no_xdg = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
            }
            res = self._run_sourced('printf "%s" "${DOCKER_HOST:-}"', env=env_no_xdg)
            self.assertEqual(res.stdout, f"unix:///run/user/{os.getuid()}/podman/podman.sock")

            # 3. Respects CIRQUE_PODMAN_SOCKET override when DOCKER_HOST is unset.
            env_sock = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_PODMAN_SOCKET": "/tmp/custom-podman.sock",
            }
            res = self._run_sourced('printf "%s" "${DOCKER_HOST:-}"', env=env_sock)
            self.assertEqual(res.stdout, "unix:///tmp/custom-podman.sock")

            # 4. Preserves existing DOCKER_HOST.
            env_existing = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "DOCKER_HOST": "unix:///tmp/already-set.sock",
            }
            res = self._run_sourced('printf "%s" "${DOCKER_HOST:-}"', env=env_existing)
            self.assertEqual(res.stdout, "unix:///tmp/already-set.sock")

            # 5. Leaves DOCKER_HOST untouched for docker runtime.
            env_docker = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "docker",
            }
            res = self._run_sourced('printf "%s" "${DOCKER_HOST:-}"', env=env_docker)
            self.assertEqual(res.stdout, "")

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
            _write_executable(
                bin_dir / "id",
                '#!/usr/bin/env bash\nif [[ "$1" = "-u" ]]; then echo "1000"; else /usr/bin/id "$@"; fi\n',
            )
            env = {
                "PATH": str(bin_dir),
                "HOME": str(tmp_path / "home"),
                "CIRQUE_CONTAINER_RUNTIME": "podman",
                "CIRQUE_VENV": str(tmp_path / "cirque-venv"),
            }
            res = self._run_sourced("__cirquetest_bootstrap_python", env=env, check=False)
            self.assertNotEqual(res.returncode, 0)
            self.assertIn("ERROR: 'socat' is required", res.stderr)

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


if __name__ == "__main__":
    unittest.main(verbosity=2)
