#!/usr/bin/env python3
#
# 프로젝트 1단계: seed 마다 새 fs.img 로 xv6 를 띄워 workload 를 돌리고
# 출력을 traces/trace_sNN.txt 로 저장한다.
#
#   make clean && make TRACE=1     (처음 한 번, FIRST 출력이 들어간 커널)
#   ./trace-xv6.py 1               (seed 1)
#   ./trace-xv6.py 1 50            (seed 1 ~ 50)
#
# 저장한 뒤 파일마다 FIRST 와 SIZE 가 하나씩 있는지 확인한다.

import os, select, subprocess, sys, time

TIMEOUT = 300   # seed 하나에 걸리는 시간 한도 (초)


def run(cmd):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def read_until(proc, out, text, timeout):
    """text 가 출력에 나올 때까지 읽는다. 나오면 True."""
    deadline = time.time() + timeout
    while text not in out.decode("utf-8", "replace"):
        left = deadline - time.time()
        if left <= 0:
            return False
        r, _, _ = select.select([proc.stdout], [], [], min(left, 1.0))
        if r:
            data = os.read(proc.stdout.fileno(), 4096)
            if not data:
                return False
            out.extend(data)
    return True


def run_seed(seed):
    run(["rm", "-f", "fs.img"])
    run(["make", "TRACE=1", "fs.img"])
    proc = subprocess.Popen(["make", "TRACE=1", "qemu"], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = bytearray()
    try:
        if not read_until(proc, out, "$ ", 60):
            raise RuntimeError("셸이 뜨지 않음")
        proc.stdin.write(f"workload {seed}\n".encode())
        proc.stdin.flush()
        if not read_until(proc, out, "workload done", TIMEOUT):
            raise RuntimeError("workload 가 끝나지 않음")
    finally:
        try:
            proc.stdin.write(b"\x01x")   # QEMU 종료 (Ctrl-A x)
            proc.stdin.flush()
            proc.wait(timeout=10)
        except Exception:
            proc.kill()
    return out.decode("utf-8", "replace").replace("\r", "")


def check(text):
    """FIRST 와 SIZE 가 inode 마다 하나씩 있는지 본다."""
    first, size = [], []
    for line in text.splitlines():
        f = line.split()
        if len(f) == 5 and f[0] == "FIRST":
            first.append(int(f[1]))
        elif len(f) == 5 and f[0] == "SIZE":
            size.append(int(f[1]))
    ok = sorted(first) == sorted(size) and len(set(first)) == len(first)
    return len(first), len(size), ok


def main():
    if len(sys.argv) not in (2, 3):
        print("usage: ./trace-xv6.py first_seed [last_seed]")
        sys.exit(1)
    lo = int(sys.argv[1])
    hi = int(sys.argv[2]) if len(sys.argv) == 3 else lo

    with open("kernel/kernel", "rb") as f:
        if b"FIRST %d" not in f.read():
            print("커널에 FIRST 출력이 없다. make clean 후 make TRACE=1 로 빌드할 것")
            sys.exit(1)

    os.makedirs("traces", exist_ok=True)
    for seed in range(lo, hi + 1):
        text = run_seed(seed)
        path = f"traces/trace_s{seed:02d}.txt"
        with open(path, "w") as f:
            f.write(text)
        nfirst, nsize, ok = check(text)
        print(f"seed {seed:2d}: FIRST {nfirst}, SIZE {nsize}, {'OK' if ok else 'MISMATCH'} -> {path}")


if __name__ == "__main__":
    main()
