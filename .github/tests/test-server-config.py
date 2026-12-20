"""Exercise the built Windows server against isolated registry fixtures."""

from contextlib import closing, contextmanager
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import winreg


SERVER_KEY = r"Software\Vircom\The 4th Coming Server"
GENERAL_KEY = SERVER_KEY + r"\GeneralConfig"
ROOT = winreg.HKEY_LOCAL_MACHINE
VIEW = winreg.KEY_WOW64_64KEY


@contextmanager
def temporary_registry_configuration():
    try:
        existing = winreg.OpenKey(ROOT, SERVER_KEY, 0, winreg.KEY_READ | VIEW)
    except FileNotFoundError:
        pass
    else:
        existing.Close()
        raise RuntimeError("Run this test on a clean Windows runner.")

    with winreg.CreateKeyEx(ROOT, SERVER_KEY, 0, winreg.KEY_CREATE_SUB_KEY | VIEW):
        pass
    try:
        try:
            with winreg.CreateKeyEx(ROOT, GENERAL_KEY, 0, winreg.KEY_QUERY_VALUE | winreg.KEY_SET_VALUE | VIEW) as key:
                yield key
        finally:
            try:
                winreg.DeleteKeyEx(ROOT, GENERAL_KEY, VIEW)
            except FileNotFoundError:
                pass
    finally:
        winreg.DeleteKeyEx(ROOT, SERVER_KEY, VIEW)


def run_server(executable, option, should_succeed):
    result = subprocess.run(
        [str(executable), option],
        cwd=executable.parent,
        capture_output=True,
        text=True,
        errors="replace",
        timeout=30,
    )
    if (result.returncode == 0) != should_succeed:
        raise AssertionError(
            f"{option} returned {result.returncode}\n{result.stdout}{result.stderr}"
        )


def copy_server(executable, directory):
    directory.mkdir()
    return Path(shutil.copy2(executable, directory))


def read_config(executable):
    path = executable.with_name("server-config.sqlite3")
    return sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)


def setting(database, section, name):
    return database.execute(
        "SELECT value FROM config_settings WHERE section = ? AND name = ?", (section, name)
    ).fetchone()


def test_import(server, directory):
    executable = copy_server(server, directory)
    section = r"Server\GeneralConfig"
    with temporary_registry_configuration() as key:
        winreg.SetValueEx(key, "SuperUser", 0, winreg.REG_SZ, "t\u00e9steur")
        winreg.SetValueEx(key, "Version", 0, winreg.REG_DWORD, 168)
        winreg.SetValueEx(key, "T4C_CRASH", 0, winreg.REG_DWORD, 1)
        winreg.SetValueEx(key, "Unsupported", 0, winreg.REG_BINARY, b"fixture")

        run_server(executable, "--import-registry", should_succeed=False)
        with closing(read_config(executable)) as database:
            assert database.execute("PRAGMA application_id").fetchone() == (0,)
            assert database.execute("SELECT name FROM sqlite_master").fetchall() == []
        winreg.DeleteValue(key, "Unsupported")

        run_server(executable, "--import-registry", should_succeed=True)
        with closing(read_config(executable)) as database:
            assert setting(database, section, "superuser") == ("t\u00e9steur",)
            assert setting(database, section, "Version") == (168,)
            assert setting(database, section, "T4C_CRASH") is None
            assert database.execute("PRAGMA integrity_check").fetchone() == ("ok",)

        winreg.SetValueEx(key, "SuperUser", 0, winreg.REG_SZ, "nouveau")
        run_server(executable, "--import-registry", should_succeed=False)
        with closing(read_config(executable)) as database:
            assert setting(database, section, "SuperUser") == ("t\u00e9steur",)
        assert winreg.QueryValueEx(key, "SuperUser") == ("nouveau", winreg.REG_SZ)


def test_local_initialization(server, directory):
    executable = copy_server(server, directory)
    run_server(executable, "--init-local-config", should_succeed=True)
    with closing(read_config(executable)) as database:
        assert setting(database, r"Server\Network", "RECV_IP") == ("127.0.0.1",)
        assert setting(database, r"Server\Network", "RECV_PORT") == (11677,)
        assert setting(database, r"Server\Characters", "StartupItem3") == ("Rusted dirk",)
    run_server(executable, "--init-local-config", should_succeed=False)


if __name__ == "__main__":
    server = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="t5c-config-") as workdir:
        test_import(server, Path(workdir) / "migration")
        test_local_initialization(server, Path(workdir) / "local")
    print("Windows registry migration and local SQLite initialization passed.")
