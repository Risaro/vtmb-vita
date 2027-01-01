"""Wait for a quiet host, then run one locked capture. Never reuse a previous label."""
import argparse
import fcntl
import json
from pathlib import Path
import subprocess
import time
from scene_lock import LOCK, compilers


def available():
    if any(compilers()):
        return False
    try:
        with LOCK.open('a') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except BlockingIOError:
        return False
    return True


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wait',type=int,default=300)
    parser.add_argument('--quiet',type=int,default=12)
    parser.add_argument('build')
    parser.add_argument('scene',choices=['CITY','BEACH'])
    parser.add_argument('mode',choices=['observe','verify','reuse','control'])
    parser.add_argument('label')
    parser.add_argument('options',nargs=argparse.REMAINDER)
    a=parser.parse_args()
    if not a.build.isalnum() or not 1<=a.quiet<a.wait:
        parser.error('invalid build name or deadline')
    folder=Path('build/bench')/a.build
    deadline=time.monotonic()+a.wait
    quiet=0
    while time.monotonic()<deadline:
        ready=(folder/'artifacts.sha256').is_file()
        if a.mode!='control':
            proof=folder/'replay.json'
            ready=ready and proof.is_file() and proof.stat().st_size>0
        if ready and available():
            quiet+=1
            if quiet>a.quiet:
                if a.mode!='control':
                    replay=json.loads(proof.read_text())
                    digest=(folder/'artifacts.sha256').read_text().split()[0]
                    if not replay['passed'] or replay['elf_sha256']!=digest:
                        raise ValueError('ELF missing replay evidence')
                return subprocess.call(['sh','tools/vita_benchmark/scene_run.sh',a.build,a.scene,a.mode,a.label,*a.options])
        else:
            quiet=0
        time.sleep(1)
    parser.error('deadline reached without idle host and verified build')


if __name__=='__main__':
    raise SystemExit(main())
