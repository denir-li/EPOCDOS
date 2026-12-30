/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* hostfs.h 的 Linux 實作，開發測試用。EPOC 的檔名不分大小寫，這裡模擬同樣的行為。
   Linux side of hostfs.h, for development.  EPOC ignores case in names; so does this. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include "host.h"
/* 目前開著的目錄（一次只有一個），以及 fix() 的兩個結果緩衝區（改名需要兩個）。
   The directory open now, one at a time, and the two result buffers of fix(); a rename needs both. */
static DIR *dir; static char dirpath[HF_PATH], fixed[2][4096];

/* errno -> 負的 DOS 錯誤碼。/ errno to a negative DOS error code. */
static int err(void)
{
    switch (errno) {
    case ENOENT: return -HF_ENOFILE; case ENOTDIR: return -HF_ENOPATH; case EEXIST: return -HF_EEXIST;
    case ENOSPC: return -HF_EFULL; case EMFILE: return -HF_EMANY; default: return -HF_EACCESS;
    }
}
/* 逐段找出大小寫不同的真實名稱 / resolve each component ignoring case */
static const char *fix(const char *p, int slot)
{
    char *o = fixed[slot], part[HF_PATH]; struct stat st;
    *o = 0;
    while (*p) {
        size_t n = strcspn(p, "/"), l = strlen(o); DIR *d; struct dirent *e;
        memcpy(part, p, n); part[n] = 0;
        sprintf(o+l, "%s", part);
        if (n && lstat(o, &st) < 0) {
            char save = o[l]; o[l] = 0;
            d = opendir(*o ? o : "."); o[l] = save;
            if (d) { while ((e = readdir(d))) if (!strcasecmp(e->d_name, part)) { strcpy(o+l, e->d_name); break; } closedir(d); }
        }
        p += n;
        if (*p) { strcat(o, "/"); p++; }
    }
    return o;
}
/* stat 的結果 -> DOS 的大小、日期、時間、屬性。/ The result of stat as DOS size, date, time and attributes. */
static void fill(HfEntry *e, const struct stat *st)
{
    struct tm t = *localtime(&st->st_mtime);
    e->size = S_ISDIR(st->st_mode) ? 0 : (u32)st->st_size;
    e->time = (u16)(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2);
    e->date = (u16)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday);
    e->attr = (u8)((S_ISDIR(st->st_mode) ? 0x10 : 0x20) | (st->st_mode & 0200 ? 0 : 1));
}
/* 以下是 hostfs.h 宣告的平台函式，說明見該檔。/ The platform functions declared in hostfs.h; see there. */
int hf_open(Host *h, const char *p, int mode, int create)
{
    int f = open(fix(p, 0), (mode == 0 ? O_RDONLY : mode == 1 ? O_WRONLY : O_RDWR) | (create ? O_CREAT|O_TRUNC : 0), 0644);
    return f < 0 ? err() : f;
}
int hf_close(Host *h, int fd) { return close(fd) < 0 ? -HF_EHANDLE : 0; }
int hf_flush(Host *h, int fd) { return 0; }
s32 hf_read(Host *h, int fd, u32 pos, u8 *b, u32 n) { ssize_t r = pread(fd, b, n, pos); return r < 0 ? err() : (s32)r; }
s32 hf_write(Host *h, int fd, u32 pos, const u8 *b, u32 n) { ssize_t r = pwrite(fd, b, n, pos); return r < 0 ? err() : (s32)r; }
int hf_resize(Host *h, int fd, u32 size) { return ftruncate(fd, size) < 0 ? err() : 0; }
int hf_settime(Host *h, int fd, u16 t, u16 d)
{
    struct tm m; struct timespec ts[2];
    memset(&m, 0, sizeof m);
    m.tm_year = (d >> 9) + 80; m.tm_mon = (d >> 5 & 15) - 1; m.tm_mday = d & 31;
    m.tm_hour = t >> 11; m.tm_min = t >> 5 & 63; m.tm_sec = (t & 31)*2; m.tm_isdst = -1;
    ts[0].tv_sec = ts[1].tv_sec = mktime(&m); ts[0].tv_nsec = ts[1].tv_nsec = 0;
    return futimens(fd, ts);
}
int hf_stat(Host *h, const char *p, HfEntry *e)
{
    struct stat st;
    if (stat(fix(p, 0), &st) < 0) return err();
    fill(e, &st); return 0;
}
int hf_setattr(Host *h, const char *p, u8 a) { return chmod(fix(p, 0), a & 1 ? 0444 : 0644) < 0 ? err() : 0; }
int hf_opendir(Host *h, const char *p)
{
    strcpy(dirpath, fix(p, 0));
    return (dir = opendir(dirpath)) ? 0 : errno == ENOENT ? -HF_ENOPATH : err();
}
int hf_readdir(Host *h, HfEntry *e)
{
    struct dirent *d; struct stat st; char p[4096+HF_PATH];
    while ((d = readdir(dir))) {
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) continue;
        sprintf(p, "%s%s", dirpath, d->d_name);
        if (stat(p, &st) < 0) continue;
        strcpy(e->name, d->d_name); fill(e, &st);
        return 1;
    }
    return 0;
}
void hf_closedir(Host *h) { closedir(dir); }
int hf_delete(Host *h, const char *p) { return unlink(fix(p, 0)) < 0 ? err() : 0; }
int hf_rename(Host *h, const char *a, const char *b) { return rename(fix(a, 0), fix(b, 1)) < 0 ? err() : 0; }
int hf_mkdir(Host *h, const char *p) { return mkdir(fix(p, 0), 0755) < 0 ? -HF_EACCESS : 0; }
int hf_rmdir(Host *h, const char *p) { return rmdir(fix(p, 0)) < 0 ? -HF_EACCESS : 0; }
int hf_space(Host *h, const char *p, u32 *t, u32 *f)
{
    struct statvfs s;
    if (statvfs(fix(p, 0), &s) < 0) return err();
    *t = 16*1024; *f = 8*1024;           /* 固定值，測試結果才會一樣 / fixed, so tests repeat */
    return 0;
}
