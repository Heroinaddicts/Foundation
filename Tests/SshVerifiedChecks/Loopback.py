"""Ephemeral loopback SSH endpoints. The session exchanges bytes only."""

import asyncio
import os
from pathlib import Path
import secrets
import sys
import tempfile

import asyncssh


HOST = "127.0.0.1"
SECRET = secrets.token_urlsafe()


class Echo(asyncssh.SSHServerSession):
    def connection_made(self, channel):
        self.channel = channel
        self.total = 0

    def pty_requested(self, term_type, term_size, term_modes):
        return term_type == "xterm-256color"

    def shell_requested(self):
        return True

    def terminal_size_changed(self, width, height, pixwidth, pixheight):
        self.channel.write(f"{width}x{height}\n".encode("ascii"))

    def data_received(self, data, datatype):
        if data.startswith(b"#"):
            if data.strip(b"#"):
                self.channel.exit(1)
                return
            self.total += len(data)
            if self.total == 8 * 1024 * 1024:
                self.channel.write(b"ACK")
        elif data == b"!":
            self.channel.write(b"Z" * (512 * 1024 + 1))
            self.channel.exit(0)
        else:
            self.channel.write(data)


class Endpoint(asyncssh.SSHServer):
    def __init__(self, target_port):
        self.target_port = target_port

    def password_auth_supported(self):
        return True

    def validate_password(self, username, password):
        return username == "fixture" and password == SECRET

    def session_requested(self):
        return False if self.target_port else Echo()

    def connection_requested(self, dest_host, dest_port, orig_host, orig_port):
        return bool(self.target_port and dest_host == HOST and dest_port == self.target_port)


def listen(key, target_port=None):
    return asyncssh.create_server(
        lambda: Endpoint(target_port), HOST, 0, config=None, server_host_keys=[key],
        encoding=None, line_editor=False, kbdint_auth=False, public_key_auth=False)


async def main():
    target_key, jump_key = [asyncssh.generate_private_key("ecdsa-sha2-nistp256") for _ in range(2)]
    with tempfile.TemporaryDirectory(dir=".") as root:
        async with listen(target_key) as target, listen(jump_key, target.get_port()) as jump:
            # A previous, different key for this same loopback endpoint must
            # never be replaced, even if the new key was explicitly confirmed.
            endpoint = f"[{HOST}]:{target.get_port()} ".encode("ascii")
            (Path(root) / "fixture_changed").write_bytes(endpoint + jump_key.export_public_key())
            env = dict(os.environ, SSH_TEST_SECRET=SECRET)
            child = await asyncio.create_subprocess_exec(
                sys.argv[1], str(target.get_port()), str(jump.get_port()),
                target_key.get_fingerprint(), jump_key.get_fingerprint(), cwd=root, env=env)
            try:
                return await asyncio.wait_for(child.wait(), 45)
            finally:
                if child.returncode is None:
                    child.kill()
                    await child.wait()


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
