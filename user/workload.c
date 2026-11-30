// user/workload.c — 프로젝트 1단계: B4 혼합 쓰기 시나리오
//
// 사용법: workload seed
//
// 표(kinds)대로 파일을 만들고, 파일마다 write 를 한 번씩 돌아가며 해서
// 여러 파일의 블록이 디스크에서 섞이게 한다.
// 파일이 목표 크기에 닿으면 아래 줄을 출력하고 닫는다.
//
//   SIZE inode 확장자 최종블록수 조각수
//
// FIRST 줄은 커널이 출력한다 (make qemu TRACE=1).
//
// 난수를 뽑는 순서 (시뮬레이터가 같은 순서로 뽑아야 같은 결과가 나온다)
//   1. 표의 줄 순서대로: 개수 → 파일마다 목표 크기 (한 번만 쓰는 파일은 이어서 시작 차례)
//   2. 파일 순서 섞기 (뒤에서부터 Fisher-Yates)
//   3. 차례마다 섞인 순서로: 계속 쓰는 파일만 이번에 쓸 양
#include "kernel/types.h"
#include "kernel/fs.h"
#include "kernel/fcntl.h"
#include "kernel/fsinfo.h"
#include "user/user.h"

// ---- 난수: seed 가 같으면 언제나 같은 값이 나온다 ----
static uint rstate;

static uint
rnd(void)
{
  rstate = rstate * 1103515245 + 12345;
  return (rstate >> 16) & 0x7fff;
}

// lo 이상 hi 이하
static int
range(int lo, int hi)
{
  return lo + rnd() % (hi - lo + 1);
}

// ---- 시나리오 표 (06 문서 5절 B4 초안) ----
struct kind {
  char *dir;        // 폴더
  char *ext;        // 확장자
  int extno;        // 확장자 번호 (커널 pathcode 와 같은 번호)
  int cmin, cmax;   // 파일 개수
  int wmin, wmax;   // 한 번에 쓰는 양 (바이트)
  int smin, smax;   // 최종 크기 (바이트). 0 이면 한 번만 쓴다
};

struct kind kinds[] = {
  { "/tmp", "tmp", 4, 8, 12,  200,  900,        0,         0 },
  { "/doc", "txt", 1, 3,  4,  512, 1024,  6 * 1024, 12 * 1024 },
  { "/log", "log", 2, 1,  2,  128,  512, 30 * 1024, 40 * 1024 },
  { "/dat", "dat", 3, 2,  2, 3072, 3072, 24 * 1024, 40 * 1024 },
  { "/log", "txt", 1, 1,  2,  128,  512, 30 * 1024, 40 * 1024 },  // ★ 로그처럼 자라는 .txt
  { "/tmp", "log", 2, 1,  2,  200,  900,        0,         0 },   // ★ 한 번만 쓰는 .log
  { "/doc", "dat", 3, 1,  2, 1024, 3072,  3 * 1024,  6 * 1024 },  // ★ 작은 .dat
};
#define NKIND ((int)(sizeof(kinds) / sizeof(kinds[0])))

// 한 번만 쓰는 파일은 0 ~ ONCE_LAST 번째 차례 중 아무 때나 생긴다.
// 계속 쓰는 파일은 0 번째 차례에 모두 연다 (열린 파일이 최대 12 + 1 개).
#define ONCE_LAST 30

#define MAXF 32
struct wfile {
  char name[16];    // 예: /log/f05.txt
  struct kind *k;
  int target;       // 목표 크기 (바이트)
  int written;      // 지금까지 쓴 양
  int start;        // 처음 쓰는 차례
  int fd;           // -1 아직 안 엶, -2 끝남
} files[MAXF];
int nf;

char buf[3072];
struct fsinfo fi;

// name = dir + "/f" + 두 자리 번호 + "." + ext
static void
makename(char *name, char *dir, int no, char *ext)
{
  char *p = name;
  for (char *s = dir; *s; s++)
    *p++ = *s;
  *p++ = '/';
  *p++ = 'f';
  *p++ = '0' + no / 10;
  *p++ = '0' + no % 10;
  *p++ = '.';
  for (char *s = ext; *s; s++)
    *p++ = *s;
  *p = 0;
}

int
main(int argc, char *argv[])
{
  if (argc != 2) {
    printf("usage: workload seed\n");
    exit(1);
  }
  int seed = atoi(argv[1]);
  rstate = seed;

  mkdir("/tmp");
  mkdir("/doc");
  mkdir("/log");
  mkdir("/dat");
  memset(buf, 'x', sizeof(buf));

  // 1. 표대로 파일 목록 만들기
  for (int i = 0; i < NKIND; i++) {
    struct kind *k = &kinds[i];
    int count = range(k->cmin, k->cmax);
    for (int c = 0; c < count; c++) {
      struct wfile *w = &files[nf];
      makename(w->name, k->dir, nf, k->ext);
      w->k = k;
      if (k->smax) {
        w->target = range(k->smin, k->smax);
        w->start = 0;
      } else {
        w->target = range(k->wmin, k->wmax);
        w->start = range(0, ONCE_LAST);
      }
      w->written = 0;
      w->fd = -1;
      nf++;
    }
  }

  // 2. 순서 섞기
  for (int i = nf - 1; i > 0; i--) {
    int j = rnd() % (i + 1);
    struct wfile t = files[i];
    files[i] = files[j];
    files[j] = t;
  }

  printf("workload seed %d files %d\n", seed, nf);

  // 3. 차례마다 파일을 한 번씩 돌며 write 1회
  int left = nf;
  for (int round = 0; left > 0; round++) {
    for (int i = 0; i < nf; i++) {
      struct wfile *w = &files[i];
      if (w->fd == -2 || round < w->start)
        continue;
      if (w->fd == -1) {
        w->fd = open(w->name, O_CREATE | O_RDWR);
        if (w->fd < 0) {
          printf("workload: open %s failed\n", w->name);
          exit(1);
        }
      }
      int n = w->k->smax ? range(w->k->wmin, w->k->wmax) : w->target;
      if (n > w->target - w->written)
        n = w->target - w->written;
      if (write(w->fd, buf, n) != n) {
        printf("workload: write %s failed\n", w->name);
        exit(1);
      }
      w->written += n;

      if (w->written == w->target) {
        // 파일이 다 자랐다. 닫기 전에 블록 수와 조각 수를 출력한다.
        if (fsdump(w->fd, &fi) < 0) {
          printf("workload: fsdump %s failed\n", w->name);
          exit(1);
        }
        printf("SIZE %d %d %d %d\n", fi.inum, w->k->extno, fi.nblocks,
               get_fragmentation(w->fd));
        close(w->fd);
        w->fd = -2;
        left--;
      }
    }
  }

  printf("workload done\n");
  exit(0);
}
