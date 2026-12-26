from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

binary = Path("bin/zircon").resolve()
with TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "www").mkdir()

    def cli(*args, ok=True):
        result = run([binary, *args], cwd=root, capture_output=True, text=True)
        assert result.returncode == (0 if ok else 1), (args, result.stderr)
        return result.stdout

    cli("init")
    config = root / "zircon.conf"
    assert "8000" in cli("check", "--config", config)
    config.write_text("port=8090\nkeep_alive=true\nmax_request_size=512\n")
    cli("init", ok=False)
    output = cli("check", "--port", "8000", "--config", config)
    assert ":8000 " in output and "keep_alive=1" in output and "max_request_size=512" in output
    for bad in ("port=-1", "port=65536", "timeout=20s", "keep_alive=nope",
                "bind=invalid", "root=missing", "max_request_size=1", "unknown=true", "x"*600):
        config.write_text(bad)
        cli("check", "--config", config, ok=False)
    cli("check", "--workers", "65", ok=False)
