"""Extract a full Linux stand run with explicit host provenance."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def result(folder):
    digest=hashlib.sha256((folder/'vtmb').read_bytes()).hexdigest()
    if digest!=(folder/'binary.sha256').read_text().split()[0]:
        raise ValueError('Linux binary does not match')
    report=dict(elf=digest,environment='Linux x86-64 x87d, OpenGL ES, no audio output',eligible=False,scenes={})
    for scene,level in (('CITY','sm_hub_1'),('BEACH','sm_pier_1')):
        log=(folder/level/'launch.log').read_text(errors='replace')
        if '+map '+level not in log or '[play] end' not in log or '[crash]' in log:
            raise ValueError('failed or incomplete '+level)
        cpu=re.findall(r'\[cpu\] idle: ([\d.]+) ms per frame over 240 frames',log)
        metrics=re.findall(r'\[budget\] stand 240 frames, ([\d.]+) fps, p95 ([\d.]+) ms, p99 ([\d.]+) ms, max ([\d.]+) ms',log)
        if len(cpu)!=1 or len(metrics)!=1:
            raise ValueError('unexpected window '+level)
        row=dict(zip(('fps_rounded','p95_ms','p99_ms','worst_ms'),map(float,metrics[0])))
        row.update(main_thread_cpu_ms=float(cpu[0]),frames=240,
                   gl=next(l for l in log.splitlines() if l.startswith('[gl] ')))
        report['scenes'][scene]=row
    return report


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder',type=Path)
    print(json.dumps(result(p.parse_args().folder),indent=2))
