/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 見 hostfs.h。C89、無 malloc、無平台呼叫 / see hostfs.h; C89, no malloc, no platform calls.

   長檔名：不合 8.3 的名稱給一個別名：前 4 個可用的字、~、由全名算出的 3 個字（例如 WELC~7QK.TXT）。
   不照順序編號，因為刪掉前面的檔案後，後面的別名不能跟著變。別名只存在這裡，不會寫回主機。
   Long names: a name that is not 8.3 gets an alias made of its first 4 usable characters, a tilde and
   3 characters hashed from the whole name.  Not a running number, since deleting one file must not
   rename the others.  Aliases exist only here and are never written to the host.

   雙位元組檔名：DOS 核心轉大寫時會改到第二位元組（台 A5 78 -> A5 58），所以記下程式原本傳入的
   路徑，換回正確的位元組。只適用於這裡的磁碟機，A: 由 DOS 自己處理。第二位元組是 5Ch 的字（功、許……）會被核心當成 \\，沒辦法用在檔名。
   Double-byte names: the DOS kernel upper-cases trail bytes too, so the path the program passed is
   remembered and the original bytes are put back; on these drives only, not on A:.  Characters whose trail byte is 5Ch cannot be used:
   the kernel takes it for a backslash. */
#include <string.h>
#include "host.h"
/* RD／WR：小端序存取；FAR(p)：讀 p 處的「位移、段」遠程指標，換成主機指標。
   RD and WR access little-endian values; FAR(p) turns the offset:segment pointer stored at p into a host pointer. */
#define FS   (&h->fs)
#define R(i) h->cpu->r[i]
#define RD16(p) ((u32)(p)[0] | (u32)(p)[1] << 8)
#define RD32(p) (RD16(p) | RD16((p)+2) << 16)
#define WR16(p,v) ((p)[0] = (u8)(v), (p)[1] = (u8)((v) >> 8))
#define WR32(p,v) (WR16(p, v), WR16((p)+2, (v) >> 16))
#define FAR(p) (h->cpu->m + ((RD16((p)+2) << 4) + RD16(p)))

/* DOS 4+ 的可交換資料區（SDA）/ offsets in the swappable data area of DOS 4+ */
/* 依序：目前的 DTA 指標、兩個完整路徑、搜尋區、找到的項目、搜尋屬性，以及擴充開檔（6C00h）的動作、屬性、模式。
   In order: the current DTA pointer, two canonical paths, the search record, the entry found, the search attribute, and
   the action, attribute and mode of an extended open (6C00h). */
#define SDA_DTA    0x0C
#define SDA_NAME1  0x9E
#define SDA_NAME2  0x11E
#define SDA_SEARCH 0x19E
#define SDA_FOUND  0x1B3
#define SDA_ATTR   0x24D
#define SDA_XACT   0x2DD
#define SDA_XATTR  0x2DF
#define SDA_XMODE  0x2E1
/* 系統檔案表（SFT）的項目 / a system file table entry */
#define SFT_COUNT 0x00
#define SFT_MODE  0x02
#define SFT_ATTR  0x04
#define SFT_INFO  0x05
#define SFT_FD    0x0B                   /* 起始叢集欄位，放我們的代號 / start cluster: our handle */
#define SFT_TIME  0x0D
#define SFT_DATE  0x0F
#define SFT_SIZE  0x11
#define SFT_POS   0x15
#define SFT_NAME  0x20

/* ------------------------------------------------------------ 名稱 / names */
static u8 upper(u8 c) { return c >= 'a' && c <= 'z' ? (u8)(c - 32) : c; }

/* 8.3 檔名可以用的字元。/ Characters allowed in an 8.3 name. */
static int legal(u8 c)
{
    return c > ' ' && !(c < 0x80 && strchr("\"*+,./:;<=>?[\\]|", c));
}

/* 主機名稱 -> 11 字元；不合 8.3 回傳 0。雙位元組字的第二位元組不轉大寫
   Host name to 11 characters, 0 if it is not 8.3.  Trail bytes keep their case. */
static int to83(const char *s, u8 *o)
{
    const u8 *p = (const u8 *)s; int i = 0, lim = 8, dot = 0;
    memset(o, ' ', 11);
    if (!*p || *p == '.') return 0;
    for (; *p; p++) {
        if (*p == '.') { if (dot || !p[1]) return 0; dot = 1; i = 8; lim = 11; continue; }
        if (!legal(*p) || i >= lim) return 0;
        o[i++] = upper(*p);
        if (IS_LEAD(*p) && IS_TRAIL(p[1])) { if (i >= lim) return 0; o[i++] = *++p; }
    }
    return 1;
}

/* o[n] 是不是雙位元組字的前半 / is o[n] the first half of a double-byte character? */
static int lead_at(const u8 *o, int n)
{
    int i = 0;
    while (i < n) i += IS_LEAD(o[i]) && IS_TRAIL(o[i+1]) ? 2 : 1;
    return i == n && IS_LEAD(o[n]) && IS_TRAIL(o[n+1]);
}

/* 給 name 造一個在快照 s 裡不重複的 8.3 別名。雙位元組字不會被切成兩半。
   Makes an 8.3 alias for name that is unique within snapshot s.  Double-byte characters are never cut in half. */
static void alias83(HostFs *f, const HfSnap *s, const char *name, u8 *o)
{
    const u8 *p = (const u8 *)name, *dot = (const u8 *)strrchr(name, '.');
    int i = 0, k, j; u32 hash = 0;
    memset(o, ' ', 11);
    for (; *p && p != dot && i < 6; p++) {
        if (!legal(*p)) continue;
        if (IS_LEAD(*p) && IS_TRAIL(p[1])) { if (i > 4) break; o[i++] = *p++; o[i++] = *p; }
        else o[i++] = upper(*p);
    }
    if (!i) o[i++] = '_';
    if (dot) for (p = dot+1, k = 8; *p && k < 11; p++) if (legal(*p)) {
        if (IS_LEAD(*p) && IS_TRAIL(p[1])) { if (k > 9) break; o[k++] = *p++; o[k++] = *p; }
        else o[k++] = upper(*p);
    }
    if (i > 4) i = lead_at(o, 3) ? 3 : 4;
    for (j = i; j < 8; j++) o[j] = ' ';
    for (p = (const u8 *)name; *p; p++) hash = hash*31 + upper(*p);
    hash ^= hash >> 15;
    for (;; hash++) {                    /* 相撞才往下找 / step on only if two collide */
        o[i] = '~';
        for (j = 0; j < 3; j++) o[i+1+j] = (u8)"0123456789ABCDEFGHJKLMNPQRSTVWXY"[hash >> 5*j & 31];
        for (j = 0; j < s->count && memcmp(f->pool[s->first+j].name, o, 11); j++) ;
        if (j == s->count) return;
    }
}

/* 不分大小寫，連第二位元組也是：COMMAND.COM 會自己轉過大寫才呼叫
   Ignores case even in trail bytes, as COMMAND.COM upper-cases names before calling */
static int match(const u8 *pat, const u8 *n)
{
    int i;
    for (i = 0; i < 11; i++) if (pat[i] != '?' && upper(pat[i]) != upper(n[i])) return 0;
    return 1;
}
/* DOS 的一段路徑 -> 11 字元樣式 / one DOS path component to an 11-character pattern */
static void pattern(const u8 *p, u8 *o)
{
    int i = 0;
    memset(o, ' ', 11);
    for (; *p && *p != '\\' && *p != '/'; p++) {
        if (*p == '.') { i = 8; continue; }
        if (*p == '*') { while (i < (i < 8 ? 8 : 11)) o[i++] = '?'; continue; }
        if (i < 11) o[i++] = upper(*p);
        if (IS_LEAD(*p) && IS_TRAIL(p[1])) { p++; if (i < 11) o[i++] = *p; }
    }
}
static int wild(const u8 *p) { for (; *p; p++) if (*p == '?' || *p == '*') return 1; return 0; }

/* -------------------------------------------------------- 目錄快照 / directory snapshots
   搜尋第一筆時把整個目錄讀進來，之後的「下一筆」都從這裡取，邊列邊刪也不會漏。空間不夠時
   丟掉最舊的。
   FindFirst reads the whole directory and FindNext continues from that copy, so deleting while
   listing skips nothing.  The oldest copies go when space runs out. */
/* 丟掉 snap[0]，後面的往前搬。/ Drops snap[0] and moves the rest down. */
static void drop_oldest(HostFs *f)
{
    int n = f->snap[0].count, i;
    memmove(f->pool, f->pool + n, (f->snap[f->snaps-1].first + f->snap[f->snaps-1].count - n) * sizeof(HfItem));
    for (i = 1; i < f->snaps; i++) { f->snap[i-1] = f->snap[i]; f->snap[i-1].first = (u16)(f->snap[i-1].first - n); }
    f->snaps--;
}
/* 在 pool[] 尾端要一格；滿了就丟舊的，*self 是自己的索引，會跟著往前移。
   Takes a slot at the end of pool[], dropping old snapshots when full; *self, our own index, moves with them. */
static HfItem *add_item(HostFs *f, HfSnap *s, int *self)
{
    while (s->first + s->count >= HF_POOL) {
        if (*self == 0) return 0;        /* 這個目錄自己就放不下 / this directory alone is too big */
        drop_oldest(f); (*self)--;
        *s = f->snap[*self];
    }
    return &f->pool[s->first + s->count];
}
/* 回傳快照編號（第幾個），負值為錯誤 / index of the new snapshot, or a negative error */
static int load_dir(Host *h, const char *path)
{
    HostFs *f = FS; HfSnap s; HfItem *it; int self, pass, r; u16 ord; u8 n[11];
    if (f->snaps == HF_SNAPS) drop_oldest(f);
    self = f->snaps;
    s.first = self ? (u16)(f->snap[self-1].first + f->snap[self-1].count) : 0;
    s.count = 0;
    if (!++f->nextid) f->nextid = 1;
    s.id = f->nextid;
    f->snap[self] = s; f->snaps++;
    for (pass = 0; pass < 2; pass++) {   /* 先收真正的 8.3 名稱，別名才不會相撞 / real 8.3 names first */
        if ((r = hf_opendir(h, path)) < 0) { f->snaps--; return r; }
        for (ord = 0; hf_readdir(h, &f->ent) > 0; ord++) {
            if (to83(f->ent.name, n) == pass) continue;
            if (!(it = add_item(f, &s, &self))) break;
            if (pass) alias83(f, &s, f->ent.name, n);
            memcpy(it->name, n, 11);
            it->attr = f->ent.attr; it->time = f->ent.time; it->date = f->ent.date; it->size = f->ent.size;
            it->ord = pass ? ord : 0xFFFF;
            s.count++; f->snap[self] = s;
        }
        hf_closedir(h);
    }
    return self;
}

/* ------------------------------------------------------------ 路徑 / paths */
static int find_drive(HostFs *f, u8 letter)
{
    int i;
    for (i = 0; i < f->drives; i++) if (f->drive[i].letter == upper(letter)) return i;
    return -1;
}

/* 記下程式傳給 INT 21h 的路徑（只記有高位元組的）/ remember the path given to INT 21h */
static void remember(HostFs *f, int slot, const u8 *p)
{
    int i, high = 0;
    for (i = 0; i < HF_RAW-1 && p[i]; i++) high |= p[i];
    if (high < 0x80) { f->raw[slot][0] = 0; return; }
    memcpy(f->raw[slot], p, i); f->raw[slot][i] = 0;
}
/* o 可能是 r 轉大寫的結果嗎？核心依 CP437 轉，高位元組也會變（中 A4 A4 -> A5 A5、A1 -> I）
   Could o be the upper-cased r?  The kernel follows CP437, which changes high bytes too. */
static int same(u8 r, u8 o)
{
    return upper(r) == o || (r >= 0x80 && (o >= 0x80 || (o && strchr("ACEINOUY", o))));
}
/* 把核心緩衝區裡的路徑換回程式原本給的雙位元組 / restore double-byte names in the kernel's buffer */
static void restore_names(HostFs *f, u8 *p)
{
    int k, n, i, j; const u8 *r;
    for (p += 3; *p; p += p[n] ? n+1 : n) {
        for (n = 0; p[n] && p[n] != '\\'; n++) ;
        for (k = 0; k < 2; k++) for (r = f->raw[k]; *r; r += r[i] ? i+1 : i) {
            for (i = 0; r[i] && r[i] != '\\' && r[i] != '/' && r[i] != ':'; i++) ;
            for (j = 0; i == n && j < n && same(r[j], p[j]); j++) ;
            if (i != n || j < n) continue;
            for (j = 0; j < n; j++) {
                if (r[j] >= 0x80) p[j] = r[j];
                if (IS_LEAD(r[j]) && IS_TRAIL(r[j+1]) && j+1 < n) { j++; p[j] = r[j]; }
            }
            k = 2; break;
        }
    }
}
/* 有萬用字元時核心已把 * 展開，長度不同，所以用 11 字元的形式比 / with wildcards, compare the
   11-character forms, as the kernel has already expanded each asterisk */
static void search_pattern(HostFs *f, const u8 *name, u8 *pat)
{
    const u8 *r = f->raw[0], *q; u8 o[11]; int j;
    pattern(name, pat);
    for (q = r; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') r = q+1;
    pattern(r, o);
    for (j = 0; j < 11 && same(o[j], pat[j]); j++) ;
    if (j == 11 && *r) memcpy(pat, o, 11);
}

/* "C:\DIR\NAME.EXT" -> 主機路徑。upto_dir：只到最後一段之前。回傳 DOS 名稱的最後一段
   To a host path; with upto_dir the last component is left out.  Returns the last DOS component. */
static const u8 *host_path(Host *h, const u8 *dos, char *out, int upto_dir)
{
    HostFs *f = FS; int d = find_drive(f, dos[0]), n, i, k, snap, tilde; const u8 *p = dos + 3, *e; u8 pat[11];
    strcpy(out, f->drive[d].root);
    n = (int)strlen(out);
    while (*p) {
        for (e = p, tilde = 0; *e && *e != '\\'; e++) if (*e == '~') tilde = 1;
        if (!*e && upto_dir) return p;
        i = 0;
        if (tilde && (snap = load_dir(h, out)) >= 0) {      /* 可能是別名 / may be an alias */
            pattern(p, pat);
            for (k = 0; k < f->snap[snap].count; k++) {
                HfItem *it = &f->pool[f->snap[snap].first + k];
                if (it->ord == 0xFFFF || memcmp(it->name, pat, 11) || hf_opendir(h, out) < 0) continue;
                for (k = it->ord; hf_readdir(h, &f->ent) > 0 && k; k--) ;
                hf_closedir(h);
                i = (int)strlen(f->ent.name);
                break;
            }
            f->snaps--;                  /* 用完就丟 / drop it again */
        }
        if (n + (i ? i : (int)(e - p)) + 2 > HF_PATH) return 0;
        if (i) memcpy(out + n, f->ent.name, i);
        else { i = (int)(e - p); memcpy(out + n, p, i); }
        n += i; out[n] = 0;
        if (!*e) return p;
        out[n++] = f->sep; out[n] = 0;
        p = e + 1;
    }
    return p;
}

/* ------------------------------------------------------ DOS 端的動作 / the operations */
static u8 *sda(Host *h, u32 off) { return h->cpu->m + FS->sda + off; }

/* 把剛開的檔案寫進 DOS 的 SFT。INFO 的位元 15 = 重導向檔案、位元 6 = 還沒寫過，低 6 位元是磁碟機。
   Records a newly opened file in the SFT of DOS.  Bit 15 of INFO marks a redirected file, bit 6 one not yet written;
   the low 6 bits are the drive. */
static void fill_sft(Host *h, u8 *s, int fd, const u8 *name, int drive)
{
    HfEntry *e = &FS->ent;
    s[SFT_ATTR] = e->attr;
    WR16(s+SFT_INFO, 0x8040 | drive);
    WR16(s+SFT_FD, fd);
    WR16(s+SFT_TIME, e->time); WR16(s+SFT_DATE, e->date);
    WR32(s+SFT_SIZE, e->size); WR32(s+SFT_POS, 0);
    pattern(name, s+SFT_NAME);
}

/* exists / missing：檔案在或不在時怎麼做 / what to do: 0 失敗 fail, 1 開啟 open, 2 清空或建立 truncate/create */
static int do_open(Host *h, u8 *s, int mode, int attr, int exists, int missing)
{
    HostFs *f = FS; const u8 *dos = sda(h, SDA_NAME1), *name = host_path(h, dos, f->p1, 0);
    int r, fd, act = 1, make;
    if (!name || !*name) return -HF_ENOPATH;
    r = hf_stat(h, f->p1, &f->ent);
    if (r < 0) {
        if (!missing || r != -HF_ENOFILE) return r;
        act = 2; make = 1;
    } else {
        if (f->ent.attr & 0x10) return -HF_EACCESS;
        if (!exists) return -HF_EEXIST;
        if (f->ent.attr & 1 && (exists == 2 || (mode & 3) != 0)) return -HF_EACCESS;
        make = exists == 2;
        if (make) act = 3;
    }
    fd = hf_open(h, f->p1, make ? 2 : mode & 3, make);
    if (fd < 0) return fd;
    if (make && attr & 0x07) hf_setattr(h, f->p1, (u8)(attr & 0x27));
    r = hf_stat(h, f->p1, &f->ent);
    if (make || r < 0) { f->ent.size = 0; f->ent.attr = (u8)((attr & 0x27) | 0x20); }
    fill_sft(h, s, fd, name, upper(dos[0]) - 'A');
    return act;
}

/* 讀或寫：位址是目前的 DTA，長度在 CX，位置在 SFT。回傳後 CX 是實際的位元組數。
   Reads or writes at the current DTA; the length is in CX and the position in the SFT.  CX returns the bytes done. */
static int do_rw(Host *h, u8 *s, int write)
{
    u32 n = R(CX), pos = RD32(s+SFT_POS), size = RD32(s+SFT_SIZE); s32 r; int fd = (int)RD16(s+SFT_FD);
    u8 *buf = FAR(sda(h, SDA_DTA));
    if (buf + n > h->cpu->m + CPU_MEM) n = (u32)(h->cpu->m + CPU_MEM - buf);
    if (!write) {
        if (pos >= size) n = 0; else if (n > size - pos) n = size - pos;
        r = n ? hf_read(h, fd, pos, buf, n) : 0;
    } else if (!n) {                     /* 寫 0 個位元組 = 把檔案長度設成目前位置 / sets the length */
        if ((r = hf_resize(h, fd, pos)) >= 0) { WR32(s+SFT_SIZE, pos); r = 0; }
    } else {                             /* 跳過檔尾再寫：先補長度 / writing past the end: extend first */
        r = pos > size ? hf_resize(h, fd, pos) : 0;
        if (r >= 0) r = hf_write(h, fd, pos, buf, n);
    }
    if (r < 0) return (int)r;
    R(CX) = (u32)r;
    pos += (u32)r;
    WR32(s+SFT_POS, pos);
    if (write) { if (pos > size && r) WR32(s+SFT_SIZE, pos); s[SFT_INFO] &= 0xBF; }
    return 0;
}

/* 同一個 SFT 可能被 DUP 或子程序共用，計數到 0 才真正關檔。
   An SFT may be shared after DUP or by a child process; the file is closed when the count reaches 0. */
static int do_close(Host *h, u8 *s)
{
    u32 n = RD16(s+SFT_COUNT); int fd = (int)RD16(s+SFT_FD);
    if (n) n--;
    WR16(s+SFT_COUNT, n);
    if (n) return 0;
    if (s[SFT_INFO+1] & 0x40) hf_settime(h, fd, (u16)RD16(s+SFT_TIME), (u16)RD16(s+SFT_DATE)); /* INT 21h AX=5701h */
    return hf_close(h, fd);
}

/* 填入找到的項目 / store a found entry */
static void found(Host *h, const u8 *name, u8 attr, u16 time, u16 date, u32 size)
{
    u8 *d = sda(h, SDA_FOUND);
    memset(d, 0, 32);
    memcpy(d, name, 11);
    d[11] = attr; WR16(d+22, time); WR16(d+24, date); WR32(d+28, size);
}
/* 接著往下找；索引 0、1 是 . 和 .. / continue a search; indexes 0 and 1 are . and .. */
static int find_next(Host *h)
{
    HostFs *f = FS; u8 *s = sda(h, SDA_SEARCH), dot[11]; HfSnap *sn = 0; u32 i = RD16(s+13); int k; u8 want = s[12];
    for (k = 0; k < f->snaps; k++) if (f->snap[k].id == RD16(s+15)) sn = &f->snap[k];
    if (!sn) return -HF_ENOMORE;
    for (; i < sn->count + 2u; i++) {
        const HfItem *it = i < 2 ? 0 : &f->pool[sn->first + i - 2];
        if (i < 2) {
            if (s[17] || !(want & 0x10)) continue;          /* 根目錄沒有 / not in the root */
            memset(dot, ' ', 11); dot[0] = '.'; if (i) dot[1] = '.';
            if (!match(s+1, dot)) continue;
            found(h, dot, 0x10, 0, 0x21, 0);
        } else {
            if (it->attr & ~want & 0x16 || !match(s+1, it->name)) continue;
            found(h, it->name, it->attr, it->time, it->date, it->attr & 0x10 ? 0 : it->size);
        }
        WR16(s+13, i+1);
        return 0;
    }
    WR16(s+13, i);
    return -HF_ENOMORE;
}
/* 搜尋區（21 位元組）的用法：[0] 磁碟機＋80h、[1-11] 樣式、[12] 屬性、[13] 下一筆的索引、[15] 快照 id、
   [17] 是不是根目錄。DOS 會把它抄進程式的 DTA，下次再原樣交回來。
   The 21-byte search record: [0] drive + 80h, [1-11] pattern, [12] attribute, [13] index of the next entry, [15]
   snapshot id, [17] whether this is the root.  DOS copies it to the program's DTA and hands it back next time. */
static int find_first(Host *h)
{
    HostFs *f = FS; const u8 *dos = sda(h, SDA_NAME1), *name = host_path(h, dos, f->p1, 1);
    u8 *s = sda(h, SDA_SEARCH), attr = *sda(h, SDA_ATTR); int r;
    if (!name) return -HF_ENOPATH;
    memset(s, 0, 21);
    s[0] = (u8)(0x80 | (upper(dos[0]) - 'A'));
    search_pattern(f, name, s+1);
    s[12] = attr;
    if (attr == 8) { found(h, (const u8 *)"EPOC       ", 8, 0, 0x21, 0); return 0; } /* 磁碟標籤 / label */
    if ((r = load_dir(h, f->p1)) < 0) return r == -HF_ENOFILE ? -HF_ENOPATH : r;
    WR16(s+15, f->snap[r].id);
    s[17] = name == dos + 3;
    r = find_next(h);
    return r == -HF_ENOMORE ? -HF_ENOFILE : r;
}

/* 刪除；FCB 呼叫可能帶萬用字元 / delete; FCB calls may pass wildcards */
static int do_delete(Host *h)
{
    HostFs *f = FS; u8 *dos = sda(h, SDA_NAME1), pat[11]; const u8 *name; int r, i, n = 0, snap, base;
    if (!wild(dos)) {
        if (!(name = host_path(h, dos, f->p1, 0)) || !*name) return -HF_ENOPATH;
        if ((r = hf_stat(h, f->p1, &f->ent)) < 0) return r;
        return f->ent.attr & 0x11 ? -HF_EACCESS : hf_delete(h, f->p1);
    }
    if (!(name = host_path(h, dos, f->p1, 1))) return -HF_ENOPATH;
    search_pattern(f, name, pat);
    if ((snap = load_dir(h, f->p1)) < 0) return snap;
    base = (int)strlen(f->p1);
    for (i = 0; i < f->snap[snap].count; i++) {
        const HfItem *it = &f->pool[f->snap[snap].first + i];
        int a, b;
        if (it->attr & 0x17 || it->ord != 0xFFFF || !match(pat, it->name) || base + 13 > HF_PATH) continue;
        for (a = 0, b = base; a < 11; a++) { if (a == 8 && it->name[8] != ' ') f->p1[b++] = '.'; if (it->name[a] != ' ') f->p1[b++] = (char)it->name[a]; }
        f->p1[b] = 0;
        if ((r = hf_delete(h, f->p1)) < 0) { f->snaps--; return r; }
        n++;
    }
    f->snaps--;
    return n ? 0 : -HF_ENOFILE;
}

/* 目標已存在就失敗，和 DOS 一樣。/ Fails if the target exists, as in DOS. */
static int do_rename(Host *h)
{
    HostFs *f = FS; const u8 *a = sda(h, SDA_NAME1), *b = sda(h, SDA_NAME2), *n; int r;
    if (wild(a) || wild(b)) return -HF_EACCESS;             /* COMMAND.COM 自己展開 / it expands them itself */
    if (upper(a[0]) != upper(b[0])) return -17;             /* 不同磁碟 / not the same device */
    if (!(n = host_path(h, a, f->p1, 0)) || !*n || !(n = host_path(h, b, f->p2, 0)) || !*n) return -HF_ENOPATH;
    if ((r = hf_stat(h, f->p1, &f->ent)) < 0) return r;
    if (hf_stat(h, f->p2, &f->ent) >= 0) return -HF_EACCESS;
    return hf_rename(h, f->p1, f->p2);
}

/* DOS 用 16 位元記叢集數，所以放大叢集直到數得下；再大就回報上限。
   DOS counts clusters in 16 bits, so the cluster size grows until the count fits; beyond that the limit is reported. */
static int do_space(Host *h)
{
    u32 total, avail, spc = 4; int d = find_drive(FS, h->cpu->sb[ES][R(DI)]);
    if (d < 0 || hf_space(h, FS->drive[d].root, &total, &avail) < 0) return -HF_EACCESS;
    while (spc < 64 && total / (spc/2) > 65000) spc *= 2;   /* 512 位元組的磁區 / 512-byte sectors */
    total /= spc/2; avail /= spc/2;
    R(AX) = spc; R(CX) = 512;
    R(BX) = total > 65000 ? 65000 : total; R(DX) = avail > 65000 ? 65000 : avail;
    return 0;
}

/* 重導向介面的入口，AX = 11xxh。先確認這次呼叫講的是我們的磁碟機，不是就回傳 0，交給別人處理。
   功能：01 刪目錄、03 建目錄、05 換目錄、06 關檔、07 寫回、08/09 讀／寫、0A/0B 鎖定、0C 剩餘空間、0E/0F 設定／
   讀取屬性、11 改名、13 刪檔、16 開檔、17 建檔、1B/1C 找第一筆／下一筆、21 從檔尾移動、2E 擴充開檔。
   Entry of the redirector interface, AX = 11xxh.  First makes sure the call concerns one of our drives; if not, returns
   0 and leaves it to others.  Functions: 01 rmdir, 03 mkdir, 05 chdir, 06 close, 07 commit, 08/09 read/write, 0A/0B
   lock, 0C free space, 0E/0F set/get attributes, 11 rename, 13 delete, 16 open, 17 create, 1B/1C find first/next,
   21 seek from the end, 2E extended open. */
int hf_int2f(Host *h)
{
    HostFs *f = FS; u32 fn = R(AX), arg; u8 *es = h->cpu->sb[ES] + R(DI); int r, sft; const u8 *n;
    if (f->state != 1 || fn < 0x1101 || fn > 0x112E) return 0;
    arg = RD16(h->cpu->sb[SS] + R(SP));  /* 有些功能的參數在堆疊頂 / some take a word on the stack */
    sft = fn >= 0x1106 && fn <= 0x110B;
    if (sft || fn == 0x1121) {           /* 看 SFT 是不是我們的 / is this one of our files? */
        if (!(es[SFT_INFO+1] & 0x80) || find_drive(f, (u8)('A' + (es[SFT_INFO] & 0x3F))) < 0) return 0;
    } else if (fn == 0x110C) {           /* ES:DI = CDS */
        if (find_drive(f, es[0]) < 0) return 0;
    } else if (fn == 0x111C) {
        if (!(*sda(h, SDA_SEARCH) & 0x80) || find_drive(f, (u8)('A' + (*sda(h, SDA_SEARCH) & 0x1F))) < 0) return 0;
    } else if (sda(h, SDA_NAME1)[1] != ':' || find_drive(f, *sda(h, SDA_NAME1)) < 0) return 0;
    if (!sft && fn != 0x1121 && fn != 0x110C && fn != 0x111C) {
        restore_names(f, sda(h, SDA_NAME1));
        if (fn == 0x1111) restore_names(f, sda(h, SDA_NAME2));
    }
    switch (fn) {
    case 0x1101: r = (n = host_path(h, sda(h, SDA_NAME1), f->p1, 0)) && *n ? hf_rmdir(h, f->p1) : -HF_ENOPATH; break;
    case 0x1103: r = (n = host_path(h, sda(h, SDA_NAME1), f->p1, 0)) && *n ? hf_mkdir(h, f->p1) : -HF_ENOPATH; break;
    case 0x1105: n = host_path(h, sda(h, SDA_NAME1), f->p1, 0);
                 r = !n ? -HF_ENOPATH : !*n ? 0 : hf_stat(h, f->p1, &f->ent) < 0 || !(f->ent.attr & 0x10) ? -HF_ENOPATH : 0; break;
    case 0x1106: r = do_close(h, es); break;
    case 0x1107: r = hf_flush(h, (int)RD16(es+SFT_FD)); break;
    case 0x1108: case 0x1109: r = do_rw(h, es, fn == 0x1109); break;
    case 0x110A: case 0x110B: r = 0; break;                 /* 只有一個程式，不用鎖 / one program only */
    case 0x110C: r = do_space(h); break;
    case 0x110E: r = (n = host_path(h, sda(h, SDA_NAME1), f->p1, 0)) && *n ? hf_setattr(h, f->p1, (u8)(arg & 0x27)) : -HF_ENOPATH; break;
    case 0x110F: n = host_path(h, sda(h, SDA_NAME1), f->p1, 0);
                 r = !n || !*n ? -HF_ENOPATH : hf_stat(h, f->p1, &f->ent);
                 if (r >= 0) { r = 0; R(AX) = f->ent.attr; R(BX) = f->ent.size >> 16; R(DI) = f->ent.size & 0xFFFF; R(CX) = f->ent.time; R(DX) = f->ent.date; } break;
    case 0x1111: r = do_rename(h); break;
    case 0x1113: r = do_delete(h); break;
    case 0x1116: r = do_open(h, es, (int)arg, 0, 1, 0); break;
    case 0x1117: r = do_open(h, es, 2, (int)arg, arg & 0x100 ? 0 : 2, 2); break;
    case 0x112E: { u32 a = RD16(sda(h, SDA_XACT));
                 r = do_open(h, es, (int)RD16(sda(h, SDA_XMODE)), (int)RD16(sda(h, SDA_XATTR)), (int)(a & 3), a & 0x10 ? 2 : 0);
                 if (r > 0) R(CX) = (u32)r; } break;        /* 1 開啟 2 建立 3 清空 / opened, created, truncated */
    case 0x111B: r = find_first(h); break;
    case 0x111C: r = find_next(h); break;
    case 0x1121: { u32 p = (R(CX) << 16 | R(DX)) + RD32(es+SFT_SIZE); r = 0; R(DX) = p >> 16; R(AX) = p & 0xFFFF; } break;
    default: return 0;
    }
    if (r < 0) { h->cpu->cf = 1; R(AX) = (u32)-r; } else h->cpu->cf = 0;
    return 1;
}

/* ------------------------------------------------------------ 掛上 / mounting */
int hf_mount(Host *h, int letter, const char *path)
{
    HostFs *f = FS; int n = (int)strlen(path);
    if (f->drives == HF_DRIVES || !n || n + 2 > HF_PATH) return -1;
    f->drive[f->drives].letter = upper((u8)letter);
    strcpy(f->drive[f->drives].root, path);
    if (path[n-1] != f->sep) { f->drive[f->drives].root[n] = f->sep; f->drive[f->drives].root[n+1] = 0; }
    f->drives++;
    return 0;
}

/* 從主機端呼叫一次 INT 21h：返回位址指向 BIOS 裡的 0F 21 / call INT 21h from the host side */
static int dos_call(Host *h, u32 ax)
{
    Cpu *c = h->cpu; u32 i;
    c->m[0xFFF10] = 0x0F; c->m[0xFFF11] = 0x21;
    cpu_jump(c, 0xF000, 0xFF10);
    R(AX) = ax;
    FS->returned = 0;
    cpu_int(c, 0x21);
    for (i = 0; i < 200000 && !FS->returned; i++) cpu_run(c, 1);
    return FS->returned;
}

/* 每次 INT 21h 都會先來這裡。做三件事：
   1. 記下程式傳入的原始路徑，供 restore_names 使用；
   2. 代為回答 AH=60h（取得完整路徑），修正被轉大寫弄壞的中文；
   3. 第一次等到外殼程式執行後，找出 SDA 和磁碟表（CDS），把我們的磁碟機填成「網路磁碟」。
   Every INT 21h comes here first, for three things:
   1. to remember the original path for restore_names;
   2. to answer AH=60h, the canonical path, with Chinese names intact;
   3. once, when the shell is running, to find the SDA and the drive table (CDS) and enter our drives as network drives. */
int hf_int21(Host *h)
{
    HostFs *f = FS; Cpu *c = h->cpu; Cpu save; u32 fn = R(AX) >> 8, step, i; u8 *lol, *cds, *e;
    if (f->state == 1) switch (fn) {     /* DS:DX（6Ch 是 DS:SI），改名另有 ES:DI / where the path is */
        case 0x56: remember(f, 1, c->sb[ES] + R(DI)); remember(f, 0, c->sb[DS] + R(DX)); break;
        case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41: case 0x43: case 0x4B: case 0x4E: case 0x5B:
            remember(f, 0, c->sb[DS] + R(DX)); break;
        case 0x6C: remember(f, 0, c->sb[DS] + R(SI)); break;
    }
    if (f->state == 1 && fn == 0x60) {   /* 完整路徑：結果也換回正確的位元組 / fix the canonical path too */
        remember(f, 0, c->sb[DS] + R(SI));
        if (!f->raw[0][0]) return 0;
        save = *c; e = c->sb[ES] + R(DI);
        if (dos_call(h, R(AX)) && !c->cf && e[1] == ':' && find_drive(f, e[0]) >= 0) restore_names(f, e);
        step = R(AX); i = c->cf;
        save.total = c->total; save.tick = c->tick; save.pending = c->pending;
        *c = save; R(AX) = step; c->cf = i;
        return 1;
    }
    if (f->state) return 0;
    if (fn == 0x4B) { f->shell = 1; return 0; }
    /* 外殼程式已經執行，磁碟表就不會再搬動 / once the shell runs, the drive table has settled */
    if (!f->shell || !(fn == 0x19 || fn == 0x0E || fn == 0x47 || fn == 0x0A || fn == 0x3D || fn == 0x4E || fn == 0x40)) return 0;
    f->state = -1;
    save = *c;
    if (dos_call(h, 0x3000) && (R(AX) & 0xFF) >= 4 && dos_call(h, 0x5200)) {
        f->lol = (u32)(c->sb[ES] - c->m) + R(BX);
        if (dos_call(h, 0x5D06) && !c->cf) {
            f->sda = (u32)(c->sb[DS] - c->m) + R(SI);
            lol = c->m + f->lol;
            cds = FAR(lol + 0x16); step = 0x58;
            for (i = 0; i < (u32)f->drives; i++) {
                u32 d = f->drive[i].letter - 'A';
                e = cds + d*step;
                if (d >= lol[0x21] || RD16(e + 0x43) & 0xC000) { f->drive[i].letter = 0; continue; } /* 超過 LASTDRIVE 或已有 / beyond LASTDRIVE, or taken */
                memset(e, 0, step);
                e[0] = (u8)('A' + d); e[1] = ':'; e[2] = '\\';
                WR16(e + 0x43, 0xC000);
                memset(e + 0x49, 0xFF, 6);
                WR16(e + 0x4F, 2);
            }
            /* 高位元組的大寫表改成不轉換，否則「中」A4 A4 會變成 A5 A5
               Upper-casing table for high bytes: identity, or A4 A4 would become A5 A5 */
            for (fn = 0x6502; fn <= 0x6504; fn += 2) {      /* 一般、檔名 / general, file names */
                R(BX) = R(DX) = 0xFFFF; R(CX) = 5; cpu_setseg(c, ES, 0xF000); R(DI) = 0xFF20;
                c->m[0xFFF20] = 0;
                if (!dos_call(h, fn) || c->cf || c->m[0xFFF20] != (fn & 0xFF)) continue;
                e = FAR(c->m + 0xFFF21);
                if (RD16(e) == 128) for (i = 0; i < 128; i++) e[2+i] = (u8)(128+i);
            }
            f->state = 1;
        }
    }
    save.total = c->total; save.tick = c->tick; save.pending = c->pending;
    *c = save;
    return 0;
}
