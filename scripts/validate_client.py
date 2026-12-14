#!/usr/bin/env python3
"""Configure, build and run CTest; no dependency installation, no publication."""
import argparse
import shlex
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', default='build-validation')
parser.add_argument('cmake_args', nargs=argparse.REMAINDER, help='Additional CMake options after --')
args = parser.parse_args()
build = (root / args.build_dir).resolve()
build.mkdir(parents=True, exist_ok=True)
extra = args.cmake_args
if extra and extra[0] == '--': extra = extra[1:]
commands = [
    ['cmake', '-S', str(root), '-B', str(build), '-DECHAT_BUILD_TESTS=ON', '-DCMAKE_BUILD_TYPE=Release', *extra],
    ['cmake', '--build', str(build), '--config', 'Release'],
    ['ctest', '--test-dir', str(build), '-C', 'Release', '--output-on-failure', '--no-tests=error'],
]
log = build / 'validation.log'
with log.open('w', encoding='utf-8') as out:
    for cmd in commands:
        line = '\n$ ' + shlex.join(cmd) + '\n'
        print(line, end='', flush=True); out.write(line); out.flush()
        try:
            with subprocess.Popen(cmd, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace') as proc:
                for line in proc.stdout:
                    print(line, end='', flush=True); out.write(line)
                rc = proc.wait()
        except OSError as exc:
            print(exc); out.write(str(exc)); rc = 1
        if rc:
            print(f'FAILED: exit {rc}; log: {log}'); sys.exit(rc)
print(f'PASS: log: {log}')
