/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 主機的資料夾變成 DOS 磁碟機 / host folders as DOS drives
   直接回應 DOS 的重導向介面（INT 2Fh AH=11h），DOS 裡不必載入驅動程式。需要 DOS 4 以上。
   Answers DOS's redirector interface (INT 2Fh AH=11h), so DOS loads no driver.  DOS 4 or later. */
#ifndef HOSTFS_H
#define HOSTFS_H
#include "cpu86.h"
struct Host;

#define HF_DRIVES 4
#define HF_PATH   256                    /* 主機路徑上限（含 0）/ longest host path */
#define HF_POOL   1200                   /* 所有搜尋共用的目錄項目數 / entries shared by all searches */
/* HF_SNAPS：同時保留的搜尋數；HF_RAW：記下程式原本路徑的長度上限。
   HF_SNAPS is how many searches are kept at once, HF_RAW the longest original path remembered. */
#define HF_SNAPS  24
#define HF_RAW    128

/* DOS 錯誤碼 / DOS error codes; hf_* 失敗時回傳負值 / returned negated by hf_* */
enum { HF_ENOFILE = 2, HF_ENOPATH = 3, HF_EMANY = 4, HF_EACCESS = 5, HF_EHANDLE = 6,
       HF_ENOMORE = 18, HF_ESHARE = 32, HF_EFULL = 39, HF_EEXIST = 80 };

/* 主機目錄裡的一個項目，由平台端填寫。/ An entry of a host directory, filled in by the platform side. */
typedef struct {
    char name[HF_PATH];
    u32  size;
    u16  time, date;                     /* DOS 格式 / DOS format */
    u8   attr;
} HfEntry;

/* HfItem：快照裡的一筆。name 是 DOS 目錄的 11 字元格式；ord 是別名項目在 hf_readdir 裡的順序，用來找回全名，
   FFFFh 表示本來就是 8.3 名稱。HfSnap：一次搜尋的快照，在 pool[] 裡佔 first 起的 count 筆；id 存進 DOS 的搜尋區。
   HfItem is one entry of a snapshot.  name is in the 11-character form of DOS directories; ord is the position of an
   aliased entry in hf_readdir, by which its full name is found again, or FFFFh for a true 8.3 name.  HfSnap is the
   snapshot of one search, count entries of pool[] from first on; its id is stored in the DOS search record. */
typedef struct { u8 name[11], attr; u16 time, date, ord; u32 size; } HfItem;
typedef struct { u16 id, first, count; } HfSnap;

typedef struct HostFs {
    int  drives;
    struct { u8 letter; char root[HF_PATH]; } drive[HF_DRIVES]; /* root 以分隔字元結尾 / ends in sep */
    char sep;
    int  state;                          /* 0 等 DOS 開好、1 已掛上、-1 放棄 / waiting, mounted, gave up */
    int  shell;                          /* 看過 EXEC / an EXEC has been seen */
    int  returned;                       /* 巢狀呼叫已返回 / the nested DOS call is back */
    u32  sda, lol;                       /* 線性位址 / linear addresses */
    HfSnap snap[HF_SNAPS]; int snaps; u16 nextid;
    HfItem pool[HF_POOL];
    HfEntry ent;                         /* 暫存，省堆疊 / scratch, to spare the stack */
    char p1[HF_PATH], p2[HF_PATH];
    u8   raw[2][HF_RAW];                 /* 程式原本傳入的路徑 / paths as the program gave them */
} HostFs;

int  hf_mount(struct Host *h, int letter, const char *path); /* 開機前呼叫 / before booting */
int  hf_int21(struct Host *h);           /* 等時機掛上 / waits for the moment to mount */
int  hf_int2f(struct Host *h);           /* 1 = 已處理 / handled */

/* ---- 平台實作 / platform side：0 或正值成功，負值為 DOS 錯誤碼 / negative = DOS error ---- */
int  hf_open(struct Host *h, const char *path, int mode, int create); /* mode 0 讀 1 寫 2 讀寫 */
int  hf_close(struct Host *h, int fd);
int  hf_flush(struct Host *h, int fd);
s32  hf_read(struct Host *h, int fd, u32 pos, u8 *buf, u32 n);
s32  hf_write(struct Host *h, int fd, u32 pos, const u8 *buf, u32 n);
int  hf_resize(struct Host *h, int fd, u32 size);
int  hf_settime(struct Host *h, int fd, u16 time, u16 date);
int  hf_stat(struct Host *h, const char *path, HfEntry *e);
int  hf_setattr(struct Host *h, const char *path, u8 attr);
int  hf_opendir(struct Host *h, const char *path);  /* path 以分隔字元結尾；一次只開一個 / one at a time */
int  hf_readdir(struct Host *h, HfEntry *e);        /* 1 有、0 沒有了；不含 . 和 .. / without . and .. */
void hf_closedir(struct Host *h);
int  hf_delete(struct Host *h, const char *path);
int  hf_rename(struct Host *h, const char *from, const char *to);
int  hf_mkdir(struct Host *h, const char *path);
int  hf_rmdir(struct Host *h, const char *path);
int  hf_space(struct Host *h, const char *path, u32 *total_kb, u32 *free_kb);
#endif
