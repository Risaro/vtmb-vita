"""Run one foreground benchmark with a shared build exclusion lock and Linux process sampling."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
import time

LOCK = Path('/tmp/vtmb-vita-benchmark.lock')
INTERVAL = 0.3
# Compare executable names, never arbitrary arguments of unrelated processes.
COMPILER = re.compile(
    r'^(?:[\w.+]+-)*(?:gcc|g\+\+|cc|c\+\+|cc1(?:plus|objplus|obj)?|clang(?:\+\+|-cl|-cc1)?|'
    r'llc|opt|llvm-(?:as|dis|link|split|objcopy|mc)|lld|ld(?:\.bfd|\.gold|\.lld)?|as|'
    r'collect2|lto1|lto-wrapper|rustc|zig|ar|ranlib|ninja|make|gmake|cmake|'
    r'build(?:_[\w-]+)?\.sh|recompile_module\.sh|link\.sh|SRW|llasm|x87opt[\w.-]*)(?:-?\d+(?:\.\d+)*)?(?:\.exe)?$'
)


def compilers():
    seen_self = False
    for pid in os.listdir('/proc'):
        if not pid.isdigit():
            continue
        if int(pid) == os.getpid():
            seen_self = True
            continue
        try:
            with open('/proc/' + pid + '/comm', 'rb') as f:
                comm = f.read().rstrip(b'\n')
            with open('/proc/' + pid + '/cmdline', 'rb') as f:
                args = f.read(4096).split(b'\0', 2)
                name = os.path.basename(args[0])
                # The shell driver remains visible even between short-lived compiler stages.
                script = b''
                if name in (b'sh', b'dash', b'bash', b'zsh') and len(args) > 1:
                    script = os.path.basename(args[1])
        except (FileNotFoundError, ProcessLookupError):
            continue  # process exited between enumeration and inspection
        for raw in (comm, name, script):
            tool = os.fsdecode(raw)
            if COMPILER.fullmatch(tool):
                yield int(pid), tool
                break
    if not seen_self:
        raise OSError('incomplete /proc enumeration')


def save(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile('w', dir=path.parent, delete=False) as out:
        json.dump(data, out, indent=2)
        out.write('\n')
    os.replace(out.name, path)


def run(command, report, lock=LOCK):
    data = dict(valid=False, complete=False, command=command, lock=str(lock), interval_s=INTERVAL,
                scans=0, conflicts=[], errors=[], child_exit=None, started=time.time())
    save(report, data)
    seen = set()

    def sample(phase):
        changed = False
        try:
            if not os.path.samestat(os.fstat(fd), lock.stat(follow_symlinks=False)):
                raise OSError('lock file replaced')
            for pid, tool in compilers():
                if (pid, tool) not in seen:
                    seen.add((pid, tool))
                    data['conflicts'].append(dict(pid=pid, tool=tool, phase=phase, time=time.time()))
                    changed = True
            data['scans'] += 1
        except OSError as exc:
            if str(exc) not in data['errors']:
                data['errors'].append(str(exc))
                changed = True
        if changed:
            save(report, data)

    fd = None
    try:
        fd = os.open(lock, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW | os.O_NONBLOCK, 0o600)
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise OSError('invalid lock')
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        sample('before')
        if not data['errors'] and not seen:
            # Let the benchmark finish cleanup even when a conflicting build starts.
            with subprocess.Popen(command, pass_fds=(fd,), env=dict(os.environ, VTMB_BENCH_GUARD=str(report.resolve()))) as proc:
                while proc.poll() is None:
                    sample('during')
                    try:
                        proc.wait(timeout=INTERVAL)
                    except subprocess.TimeoutExpired:
                        pass
                data['child_exit'] = proc.returncode
            sample('after')
            data['complete'] = True
    except OSError as exc:
        data['errors'].append(str(exc))
    finally:
        if fd is not None:
            os.close(fd)
    data['valid'] = data['child_exit'] == 0 and not data['errors'] and not seen
    data['finished'] = time.time()
    save(report, data)
    if data['errors'] or seen:
        print(f'Benchmark rejected, see {report}', file=sys.stderr)
        return 125
    code = data['child_exit']
    return code if code >= 0 else 128 - code


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ['--'] else args.command
    if not command or args.report.resolve() == LOCK:
        parser.error('specify --report FILE -- COMMAND [ARG ...]')
    raise SystemExit(run(command, args.report))
