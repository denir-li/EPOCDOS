// SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
// ==========================================================================
// EpocDos.cpp - EPOCDOS.EXE：在 EPOC32 上執行 DOS，中文由 DTRE 顯示、DIME 輸入
//               DOS on EPOC32, with Chinese shown by DTRE and typed through DIME
//
// 不用 Eikon。DOS 裡不需要任何常駐程式。
// No Eikon, and nothing resident inside DOS.
//
// 同一個目錄要有 / beside the program:
//   EPOCDOS.BIO  BIOS        EPOCDOS.FNT  8x9 半形字（CP437）/ single-byte cells
//   DOS.IMG      開機磁片 / the boot floppy (1.44 MB)
//   EPOCDOS.CFG  資料夾磁碟機（可省略）/ folder drives, optional: see LoadConfig()
//   DTRE.CP      Big5 對照表 / Big5 table
// 字型 DTRE09.GDR、DTRE07.GDR：同目錄或任一磁碟的 \Dtre\ / fonts, there or in \Dtre\
// DIME 的 PHRASE.DTB、ASSOC.DTB、CP950.DTB（、DIME.CFG）：同目錄或 \System\Fep\
// DIME's tables: there or in \System\Fep\.  沒有 DTRE 或 DIME 也能執行 / both are optional.
//
// 按鍵 / keys：Ctrl+Space 中英切換 / Chinese on and off
//   Menu 再按一鍵 / Menu, then a key：a-z = Alt+字母，1-9、0 = F1-F10，Menu = F10，
//   Tab = 框線判斷（自動、關、全部單位元組）/ line-drawing detection，Esc = 結束 / quit
//   Enter = 圖形畫面反白 / invert graphics
// 圖形遊戲常自己接鍵盤中斷，這時送按下和放開的掃描碼，Fn 當 Alt
// Programs that hook the keyboard interrupt get make and break codes, with Fn as Alt
// ==========================================================================
#include <e32std.h>
#include <e32base.h>
#include <e32keys.h>
#include <f32file.h>
#include <w32std.h>
#include <gdi.h>
#include <fbs.h>
#include "DtreFace.h"
extern "C" {
#include "host.h"
#include "epglue.h"

// EUSER 只有 memcpy 和 memset / EUSER has only memcpy and memset
void* memmove(void* d, const void* s, unsigned int n) { Mem::Copy(d, s, n); return d; }
int memcmp(const void* a, const void* b, unsigned int n) { return Mem::Compare((const TUint8*)a, n, (const TUint8*)b, n); }
unsigned int strlen(const char* s) { const char* p = s; while (*p) p++; return p - s; }
char* strcpy(char* d, const char* s) { Mem::Copy(d, s, strlen(s) + 1); return d; }
char* strchr(const char* s, int c) { for (; *s != (char)c; s++) if (!*s) return NULL; return (char*)s; }
char* strrchr(const char* s, int c) { const char* r = NULL; for (; *s; s++) if (*s == (char)c) r = s; return (char*)r; }
}

// 虛擬畫面固定是 80 欄 x 25 列；螢幕比它小時（Revo、OsariS）顯示其中一部分並跟著游標移動。
// The virtual screen is always 80 by 25; a smaller display (Revo, OsariS) shows part of it and follows the cursor.
const TInt KVirtW = 640, KVirtH = 25 * 9;   // 80x25 格 / cells
const TInt KCellW = 8, KCellH = 9;
const TInt KPitch = KVirtW / 4;             // 2bpp
const TInt KSlice = 4000;                   // 一次執行的指令數 / instructions per slice
const TInt KMaxTabs = DIME_MAX_TABLES + 1;
const TInt KCache = 256;                    // 全形字快取（2 的次方）/ wide glyph cache

const TInt KMaxFiles = 24;                  // DOS 同時開的檔案 / files DOS may hold open

// 一個全形字的 16x9 點陣，每列兩個位元組。/ The 16x9 bitmap of a wide character, two bytes a row.
struct TWide { dtre_char32 iChar; TUint8 iBits[2 * KCellH]; };

// 整個程式就是這個物件：模擬器狀態、視窗、字型、輸入法都在裡面。公開的成員給下面的 C 回呼使用，它們由
// Host::user 拿到這個物件。
// The whole program is this object: emulator state, window, fonts and input method.  The public members serve the C
// callbacks below, which get here through Host::user.
class CEpocDos : public CBase {
public:
    ~CEpocDos();
    void ConstructL();
    void RunL();
    // 給 C 的回呼用 / for the C callbacks
    void Cell(TInt aRow, TInt aCol, TInt aKind, const u8* aCell, TInt aCursor);
    TInt ReadTable(dime_u16 aT, dime_u32 aOff, dime_u16 aLen, void* aDst);
    ep_ime& Ime() { return iIme; }
    void Emit(const ep_event* aEv);
    RFile iImage;
    RFs iFs;
    RFile iFile[KMaxFiles];                 // 資料夾磁碟機開的檔案 / files on folder drives
    TBool iFileUsed[KMaxFiles];
    RDir iScan;
    TEntry iEntry;
    TUint iAlt;                             // 按下 Alt 的時間，0 = 沒有 / when Alt went down, 0 = up
    TUint8 iRtc[38];                        // 上次給 BIOS 的時間 / the time last given to the BIOS
    TBool iRtcSet;
    TUint iRtcTick;
    TUint iBusy;                            // 上次有動靜的時間（TickCount）/ last activity
private:
    // 檔案與字型：OpenData 依序在各目錄找檔案；SlurpL 整個讀進記憶體；OpenFont 安裝並開啟 GDR 字型
    // Files and fonts: OpenData looks through the folders, SlurpL reads a whole file, OpenFont installs and opens a GDR font
    TInt OpenData(RFile& aFile, const TDesC& aName, TBool aFep = EFalse);
    TUint8* SlurpL(const TDesC& aName, TInt& aLen);
    CDtreFace* OpenFont(const TDesC& aName, CFont*& aFont, TInt& aId);
    TBool LoadTable(const TDesC& aName, TBool aAttach);
    void StartImeL();
    // 畫面：FromBig5 轉 Unicode；Wide 取得全形字點陣（有快取）；Half 把 8x9 點陣畫成 2bpp；Refresh 更新有變的
    // 部分；Bar 重畫狀態列；Show 送到螢幕；Picture 處理圖形與 40 欄
    // Display: FromBig5 to Unicode; Wide yields a wide bitmap, cached; Half paints 8x9 bits as 2bpp; Refresh updates what
    // changed; Bar redraws the status row; Show copies to the screen; Picture does graphics and 40 columns
    dtre_char32 FromBig5(TUint aLead, TUint aTrail) const;
    const TUint8* Wide(dtre_char32 aChar);
    void Half(TUint8* aDst, const TUint8* aGlyph, TInt aStep, TUint aAttr, TBool aCursor);
    TInt Refresh();
    void Bar();
    void BarText(const TUint8* aText, TInt aCol);
    void Show(TInt aY0, TInt aY1);
    TInt Picture();
    // 按鍵：Key 收字元事件，Raw 收按下與放開，MenuKey 是 Menu 之後的那一鍵。Tall：圖形會蓋到狀態列的位置
    // Keys: Key takes character events, Raw presses and releases, MenuKey the key after Menu.  Tall: the picture needs the
    // room of the status row
    void Press(TUint aBios, TBool aAlt = EFalse);
    void Raw(const TKeyEvent& aKey, TBool aDown);
    TBool Tall() const { return iKind >= VK_GFX320 && iSize.iHeight <= 200; }
    void Key(const TKeyEvent& aKey);
    void MenuKey(const TKeyEvent& aKey);
    void Events();

    void LoadConfig();
    void Mount(TInt aLetter, const TDesC& aPath);
    // 程式所在的目錄，以及模擬器本身；iChunk 是 1 MB 的 DOS 記憶體
    // Our own folder, and the emulator itself; iChunk is the 1 MB of DOS memory
    TFileName iDir;
    RChunk iChunk;
    Cpu iCpu;
    Host iHost;
    TextPage iPage;
    TBool iImageOpen, iQuit, iMenu;

    // 視窗伺服器與畫面 / window server and drawing
    RWsSession iWs;
    CWsScreenDevice* iDev;
    CWindowGc* iGc;
    RWindowGroup iWg;
    RBackedUpWindow iWin;
    CFbsBitmap* iBmp;                       // 整頁，永遠 640x225 / the whole page
    CFbsBitmap* iBarBmp;                    // 狀態列 / the status row
    TUint8* iPix;
    TSize iSize;
    TPoint iView;                           // 小螢幕看到的左上角 / origin shown on small screens
    TInt iBarY;
    TInt iKind;                             // 目前的顯示模式 VK_* / the display mode shown
    TPoint iAt;                             // 圖形畫在視窗的哪裡 / where graphics go in the window
    TBool iBarUp;                           // 狀態列在螢幕上 / the status row is on screen
    TInt iY0, iY1;                          // 要送到螢幕的範圍 / rows to be shown
    TRequestStatus iEvent;
    RTimer iTimer;

    TUint8* iNarrow;                        // EPOCDOS.FNT
    TUint8* iBig5;                          // DTRE.CP
    CDtreFace *iFace, *iSmall;
    CFont *iFont, *iFont7;
    TInt iFontId, iFontId7;
    TInt iTop;                              // 漢字墨跡離字型頂端 / rows above a hanzi's ink
    TWide iCache[KCache];
    TUint16 iExpand[256];                   // 1bpp（MSB 在前）-> 2bpp 遮罩（LSB 在前）

    // 輸入法：開著的表格檔案、DIME 的狀態。iTab 的索引就是 DIME 的表格編號
    // Input method: the open table files and the state of DIME.  Indexes of iTab are DIME's table numbers
    RFile iTab[KMaxTabs];
    TInt iTabSize[KMaxTabs];
    TInt iTabs;
    dime_env iEnv;
    TAny* iImeMem;
    dime_ctx* iCtx;
    ep_ime iIme;
    TBool iImeOk;
    TInt iMips;                             // 1/100 MIPS
#ifdef EPOCDOS_PROFILE
    TUint iDraw;                            // 重畫用掉的時間 / ticks spent drawing
#endif
};

// ==================== C 回呼 / callbacks from the portable C part ====================
extern "C" {
// 磁碟回呼：讀寫 DOS.IMG，每次寫入都立即寫回，免得突然斷電時壞掉
// The disk callback on DOS.IMG; every write is flushed, in case the power goes
u32 host_disk(Host* h, int aDrive, int aWrite, u32 aSector, u8* aBuf, u32 aLen)
{
    CEpocDos* d = (CEpocDos*)h->user;
    TInt pos = aSector * 512;
    d->iBusy = User::TickCount();
    if (aDrive != 1 || d->iImage.Seek(ESeekStart, pos) != KErrNone) return 0;
    if (aWrite) {
        if (d->iImage.Write(TPtrC8(aBuf, aLen)) != KErrNone) return 0;
        d->iImage.Flush();
        return aLen & 0xFF;
    }
    TPtr8 p(aBuf, aLen);
    d->iImage.Read(p, aLen);
    return p.Length() & 0xFF;
}
void host_rtc(Host* h, u8* aTm)
{
    // 遊戲會一直問時間，而日期換算很慢；1/64 秒內回答同一個時間
    // Games ask for the time all the time and the date arithmetic is slow: one answer per 1/64 s
    CEpocDos* d = (CEpocDos*)h->user;
    TUint tick = User::TickCount();
    if (d->iRtcSet && d->iRtcTick == tick) { Mem::Copy(aTm, d->iRtc, 38); return; }
    TTime now;
    now.HomeTime();
    TDateTime t = now.DateTime();
    TInt v[9], i, ms = t.MicroSecond() / 1000;
    v[0] = t.Second(); v[1] = t.Minute(); v[2] = t.Hour(); v[3] = t.Day() + 1; v[4] = t.Month();
    v[5] = t.Year() - 1900; v[6] = now.DayNoInWeek(); v[7] = now.DayNoInYear() - 1; v[8] = 0;
    v[6] = (v[6] + 1) % 7;                  // EPOC 從星期一算起 / EPOC counts from Monday
    for (i = 0; i < 36; i++) aTm[i] = (u8)(v[i >> 2] >> (i & 3) * 8);
    aTm[36] = (u8)ms; aTm[37] = (u8)(ms >> 8);
    Mem::Copy(d->iRtc, aTm, 38);
    d->iRtcTick = tick;
    d->iRtcSet = ETrue;
}

// ---- hostfs.h 的 EPOC 實作 / the EPOC side of hostfs.h ----
// D：取得物件，並記下「剛才有動靜」，免得忙著存取檔案時被當成閒置
// D gets the object and notes the activity, so that file access is not mistaken for idling
#define D CEpocDos* d = (CEpocDos*)h->user; d->iBusy = User::TickCount()
static TPtrC Path(const char* aP) { return TPtrC((const TText*)aP, strlen(aP)); }
// EPOC 錯誤碼 -> 負的 DOS 錯誤碼 / an EPOC error code to a negative DOS one
static int Err(TInt aErr)
{
    switch (aErr) {
    case KErrNone: return 0;
    case KErrNotFound: return -HF_ENOFILE;
    case KErrPathNotFound: case KErrNotReady: return -HF_ENOPATH;
    case KErrAlreadyExists: return -HF_EEXIST;
    case KErrInUse: return -HF_ESHARE;
    case KErrDiskFull: return -HF_EFULL;
    default: return -HF_EACCESS;
    }
}
// TEntry -> DOS 格式的屬性、大小、時間。EPOC 的月、日從 0 算起；DOS 從 1980 年開始
// TEntry to DOS attributes, size and time.  EPOC counts months and days from 0; DOS dates start in 1980
static void Fill(HfEntry* aOut, const TEntry& aIn)
{
    TDateTime t = aIn.iModified.DateTime();
    aOut->attr = (u8)(aIn.iAtt & 0x37);
    aOut->size = aIn.IsDir() ? 0 : aIn.iSize;
    aOut->time = (u16)(t.Hour() << 11 | t.Minute() << 5 | t.Second() / 2);
    aOut->date = (u16)(t.Year() < 1980 ? 0x21 : (t.Year() - 1980) << 9 | (t.Month() + 1) << 5 | (t.Day() + 1));
}
int hf_open(Host* h, const char* p, int mode, int create)
{
    D; TInt i, r;
    for (i = 0; i < KMaxFiles && d->iFileUsed[i]; i++) {}
    if (i == KMaxFiles) return -HF_EMANY;
    RFile& f = d->iFile[i];
    if (create) r = f.Replace(d->iFs, Path(p), EFileWrite | EFileShareAny);
    else if (mode) r = f.Open(d->iFs, Path(p), EFileWrite | EFileShareAny);
    else {
        r = f.Open(d->iFs, Path(p), EFileRead | EFileShareReadersOnly);
        if (r == KErrInUse) r = f.Open(d->iFs, Path(p), EFileRead | EFileShareAny);     // DOS 也開著寫 / also open for writing
    }
    if (r != KErrNone) return Err(r);
    d->iFileUsed[i] = ETrue;
    return i;
}
// fd 是不是開著的檔案 / whether fd is an open file
static TBool Good(CEpocDos* d, int fd) { return fd >= 0 && fd < KMaxFiles && d->iFileUsed[fd]; }
int hf_close(Host* h, int fd)
{
    D;
    if (!Good(d, fd)) return -HF_EHANDLE;
    d->iFile[fd].Close();
    d->iFileUsed[fd] = EFalse;
    return 0;
}
int hf_flush(Host* h, int fd) { D; return Good(d, fd) ? Err(d->iFile[fd].Flush()) : -HF_EHANDLE; }
s32 hf_read(Host* h, int fd, u32 pos, u8* b, u32 n)
{
    D;
    if (!Good(d, fd)) return -HF_EHANDLE;
    TPtr8 t(b, n);
    TInt r = d->iFile[fd].Read(pos, t, n);
    return r == KErrNone ? t.Length() : Err(r);
}
s32 hf_write(Host* h, int fd, u32 pos, const u8* b, u32 n)
{
    D;
    if (!Good(d, fd)) return -HF_EHANDLE;
    TInt r = d->iFile[fd].Write(pos, TPtrC8(b, n));
    return r == KErrNone ? (s32)n : Err(r);
}
int hf_resize(Host* h, int fd, u32 size) { D; return Good(d, fd) ? Err(d->iFile[fd].SetSize(size)) : -HF_EHANDLE; }
int hf_settime(Host* h, int fd, u16 t, u16 dt)
{
    D;
    if (!Good(d, fd)) return -HF_EHANDLE;
    TInt mon = (dt >> 5 & 15) - 1, day = (dt & 31) - 1;
    if (mon < 0 || mon > 11 || day < 0 || day > 27) { if (mon < 0 || mon > 11 || day < 0 || day >= Time::DaysInMonth((dt >> 9) + 1980, TMonth(mon))) return 0; }
    if (t >> 11 > 23 || (t >> 5 & 63) > 59 || (t & 31) > 29) return 0;
    return Err(d->iFile[fd].SetModified(TTime(TDateTime((dt >> 9) + 1980, TMonth(mon), day, t >> 11, t >> 5 & 63, (t & 31) * 2, 0))));
}
int hf_stat(Host* h, const char* p, HfEntry* e)
{
    D;
    TInt r = d->iFs.Entry(Path(p), d->iEntry);
    if (r == KErrNone) Fill(e, d->iEntry);
    return Err(r);
}
int hf_setattr(Host* h, const char* p, u8 a) { D; return Err(d->iFs.SetAtt(Path(p), a & 0x27, ~a & 0x27)); }
int hf_opendir(Host* h, const char* p)
{
    D; TFileName n(Path(p));
    n.Append('*');
    TInt r = d->iScan.Open(d->iFs, n, KEntryAttDir | KEntryAttHidden | KEntryAttSystem);
    return r == KErrNotFound ? -HF_ENOPATH : Err(r);
}
int hf_readdir(Host* h, HfEntry* e)
{
    D;
    if (d->iScan.Read(d->iEntry) != KErrNone) return 0;
    TInt n = Min(d->iEntry.iName.Length(), HF_PATH - 1);
    Mem::Copy(e->name, d->iEntry.iName.Ptr(), n);
    e->name[n] = 0;
    Fill(e, d->iEntry);
    return 1;
}
void hf_closedir(Host* h) { D; d->iScan.Close(); }
int hf_delete(Host* h, const char* p) { D; return Err(d->iFs.Delete(Path(p))); }
int hf_rename(Host* h, const char* a, const char* b) { D; return Err(d->iFs.Rename(Path(a), Path(b))); }
// 目錄要以 \ 結尾；失敗時 DOS 慣例是「拒絕存取」/ directories need the final backslash
static int DirOp(Host* h, const char* p, TBool aMake)
{
    D; TFileName n(Path(p));
    if (n.Length() == n.MaxLength()) return -HF_ENOPATH;
    n.Append('\\');
    TInt r = aMake ? d->iFs.MkDir(n) : d->iFs.RmDir(n);
    return r == KErrNone ? 0 : r == KErrPathNotFound ? -HF_ENOPATH : -HF_EACCESS;
}
int hf_mkdir(Host* h, const char* p) { return DirOp(h, p, ETrue); }
int hf_rmdir(Host* h, const char* p) { return DirOp(h, p, EFalse); }
int hf_space(Host* h, const char* p, u32* total, u32* avail)
{
    D; TVolumeInfo v;
    TInt r = d->iFs.Volume(v, (p[0] & 0xDF) - 'A');
    if (r != KErrNone) return Err(r);
    v.iSize >>= 10; v.iFree >>= 10;
    *total = v.iSize.Low(); *avail = v.iFree.Low();
    return 0;
}

// C 的函式指標轉回物件的方法；user／ctx 就是 this
// From C function pointers back to methods; user and ctx are `this`
static void draw_cell(void* aCtx, int aRow, int aCol, int aKind, const u8* aCell, int aCursor)
{
    ((CEpocDos*)aCtx)->Cell(aRow, aCol, aKind, aCell, aCursor);
}
static int ime_read(void* aUser, dime_u16 aT, dime_u32 aOff, dime_u16 aLen, void* aDst)
{
    return ((CEpocDos*)aUser)->ReadTable(aT, aOff, aLen, aDst);
}
static dime_bool ime_can_output(void* aUser, dime_char32 aC) { return ep_can_output(&((CEpocDos*)aUser)->Ime(), aC); }
static void ime_emit(void* aUser, const ep_event* aEv) { ((CEpocDos*)aUser)->Emit(aEv); }
}

// ==================== 檔案 / files ====================
// 在程式目錄找 aName；aFep 時再找 \System\Fep\。成功時 aFile 已開啟
// Looks for aName in our folder and, with aFep, in \System\Fep\.  On success aFile is open
TInt CEpocDos::OpenData(RFile& aFile, const TDesC& aName, TBool aFep)
{
    TFileName path(iDir);
    path.Append(aName);
    TInt r = aFile.Open(iFs, path, EFileRead | EFileShareReadersOnly);
    for (TInt k = 0; r != KErrNone && aFep && k < 2; k++) {     // 程式的磁碟，再來 C: / our drive, then C:
        path = k ? _L("C:") : iDir.Left(2);
        path.Append(_L("\\System\\Fep\\"));
        path.Append(aName);
        r = aFile.Open(iFs, path, EFileRead | EFileShareReadersOnly);
    }
    return r;
}

// 讀進整個檔案；找不到或記憶體不足回傳 NULL，呼叫端用 User::Free 釋放
// Reads a whole file; NULL if missing or out of memory.  Free it with User::Free
TUint8* CEpocDos::SlurpL(const TDesC& aName, TInt& aLen)
{
    RFile f;
    if (OpenData(f, aName) != KErrNone) return NULL;
    TInt size = 0;
    f.Size(size);
    TUint8* p = (TUint8*)User::Alloc(size + 1);
    if (p) {
        TPtr8 d(p, 0, size);
        f.Read(d, size);
        aLen = d.Length();
    }
    f.Close();
    return p;
}

// ==================== 字型 / fonts ====================
// 找 GDR 字型：先看程式目錄，再看每個磁碟的 \Dtre\。用檔案裡的 UID 開字型，所以不必知道字型名稱。
// aId 記下是不是由我們安裝的（-1 = 不是），結束時才知道要不要移除
// Finds a GDR font, in our folder and then in \Dtre\ on every drive, and opens it by the UID in the file, so its name
// need not be known.  aId is -1 unless we installed the font, which tells the destructor whether to remove it
CDtreFace* CEpocDos::OpenFont(const TDesC& aName, CFont*& aFont, TInt& aId)
{
    for (TInt d = -1; d < 26; d++) {
        TFileName path;
        if (d < 0) path = iDir;
        else {
            TDriveInfo info;
            if (iFs.Drive(info, d) != KErrNone || info.iType == EMediaNotPresent || info.iType == EMediaUnknown ||
                info.iType == EMediaRom)
                continue;
            path.Append('A' + d);
            path.Append(_L(":\\Dtre\\"));
        }
        path.Append(aName);
        RFile f;
        if (f.Open(iFs, path, EFileRead | EFileShareReadersOnly) != KErrNone) continue;
        TBuf8<28> head;
        f.Read(head, 28);
        f.Close();
        if (head.Length() < 28) continue;
        TUid uid;                           // 同 DtreEpoc.cpp / as in DtreEpoc.cpp
        uid.iUid = (head[24] | (head[25] << 8) | (head[26] << 16) | (head[27] << 24)) - 1;
        TInt id;
        aId = iDev->AddFile(path, id) == KErrNone ? id : -1;
        TAlgStyle style;
        if (iDev->GetFontById(aFont, uid, style) == KErrNone) return CDtreFace::New(aFont);
        aFont = NULL;
        if (aId != -1) iDev->RemoveFile(aId);
        aId = -1;
    }
    return NULL;
}

// DTRE.CP：[6]、[7] 是前導位元組的範圍，檔頭之後每個前導位元組一列，每項 2 位元組。查不到回傳 U+FFFD
// DTRE.CP: [6] and [7] give the lead byte range; after the header comes a row per lead byte, 2 bytes an entry.
// U+FFFD when there is no mapping
dtre_char32 CEpocDos::FromBig5(TUint aLead, TUint aTrail) const
{
    if (!iBig5 || aLead < iBig5[6] || aLead > iBig5[7] || aTrail < 0x40 || aTrail > 0xFE) return 0xFFFD;
    const TUint8* e = iBig5 + DTRE_CP_HDR + 2 * ((aLead - iBig5[6]) * DTRE_CP_TRAILS + aTrail - 0x40);
    return e[0] | e[1] << 8;
}

// CP437 的 B3h-DAh / the CP437 line-drawing characters
static const TUint16 KLines[40] = {
    0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255D,0x255C,0x255B,0x2510,
    0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0x255E,0x255F,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,
    0x2567,0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256B,0x256A,0x2518,0x250C };

// 直接對映的快取：DTRE 畫一個字比查快取慢很多，而畫面上的字常常重複
// A direct-mapped cache: drawing with DTRE is far slower than a lookup, and characters on a screen repeat
const TUint8* CEpocDos::Wide(dtre_char32 aChar)
{
    TWide& w = iCache[(aChar ^ aChar >> 8) & (KCache - 1)];
    TInt i, y;
    if (w.iChar == aChar) return w.iBits;
    w.iChar = aChar;
    Mem::FillZ(w.iBits, sizeof(w.iBits));
    // 全形框線：左半用 CP437 的同一個字，右半接一段橫線，才能跨格相連
    // Wide line drawing: the CP437 glyph, then a horizontal line on the right if it has a right arm
    if (aChar >= 0x2500 && aChar < 0x2570) for (i = 0; i < 40; i++) if (KLines[i] == aChar) {
        const TUint8* g = iNarrow + (0xB3 + i) * KCellH;
        for (y = 0; y < KCellH; y++) {
            w.iBits[2 * y] = g[y];
            w.iBits[2 * y + 1] = (TUint8)(g[y] & 1 ? 0xFF : 0);
        }
        return w.iBits;
    }
    if (!iFace) {                           // 沒有字型：方框 / no font: a box
        for (y = 0; y < KCellH; y++) {
            TBool edge = y == 0 || y == KCellH - 1;
            w.iBits[2 * y] = (TUint8)(edge ? 0x1F : 0x10);
            w.iBits[2 * y + 1] = (TUint8)(edge ? 0xF8 : 0x08);
        }
        return w.iBits;
    }
    dtre_surface s;
    Mem::FillZ(&s, sizeof(s));
    s.base = w.iBits;
    s.pitch = 2;
    s.format = DTRE_FMT_1BPP;
    s.clip_x1 = 16;
    s.clip_y1 = KCellH;
    dtre_paint ink = { 1, 0, DTRE_ROP_OVER };
    iFace->Draw(s, (16 - iFace->Width(aChar) + 1) / 2, -iTop, aChar, ink);
    return w.iBits;
}

// ==================== 畫一格 / drawing a cell ====================
// aStep 是字形每列相隔的位元組數。4 級灰階：iExpand 把 8 個點展開成 16 位元遮罩，再用遮罩選前景或背景
// aStep is the distance between glyph rows.  Four greys: iExpand turns 8 dots into a 16-bit mask, which then selects
// foreground or background
void CEpocDos::Half(TUint8* aDst, const TUint8* aGlyph, TInt aStep, TUint aAttr, TBool aCursor)
{
    TInt f = cga_lum[aAttr & 15], b = cga_lum[aAttr >> 4 & 7];
    if (f - b < 6 && b - f < 6) f = b < 8 ? 15 : 0;             // 對比不足 / keep it readable
    if (aAttr == 7) f = 15;
    // 黑底白字換成白底黑字，LCD 比較清楚；0 是黑 / inverted for the LCD; 0 is black
    TUint fg = (3 - f / 4) * 0x5555, bg = (3 - b / 4) * 0x5555;
    for (TInt y = 0; y < KCellH; y++, aDst += KPitch, aGlyph += aStep) {
        TUint m = iExpand[aCursor && y >= KCellH - 2 ? (TUint8)~*aGlyph : *aGlyph];
        m = (m & fg) | (~m & bg);
        aDst[0] = (TUint8)m;
        aDst[1] = (TUint8)(m >> 8);
    }
}

// tp_update 的回呼：畫一格，並擴大要送到螢幕的範圍
// The callback of tp_update: draws a cell and widens the range to be shown
void CEpocDos::Cell(TInt aRow, TInt aCol, TInt aKind, const u8* aCell, TInt aCursor)
{
    TUint8* d = iPix + aRow * KCellH * KPitch + aCol * 2;
    if (aKind == K_LEAD) {
        const TUint8* g = Wide(FromBig5(aCell[0], aCell[2]));
        Half(d, g, 2, aCell[1], aCursor);
        Half(d + 2, g + 1, 2, aCell[3], aCursor);
    } else Half(d, iNarrow + aCell[0] * KCellH, 1, aCell[1], aCursor);
    iY0 = Min(iY0, aRow * KCellH);
    iY1 = Max(iY1, (aRow + 1) * KCellH);
}

// 把 iBmp 的 [aY0, aY1) 列送到螢幕 / show rows [aY0, aY1) of the page
void CEpocDos::Show(TInt aY0, TInt aY1)
{
    aY0 = Max(aY0, iView.iY);
    aY1 = Min(aY1, iView.iY + iBarY);
    if (aY0 >= aY1) return;
    iGc->Activate(iWin);
    iGc->BitBlt(TPoint(0, aY0 - iView.iY), iBmp, TRect(iView.iX, aY0, iView.iX + Min(iSize.iWidth, KVirtW), aY1));
    iGc->Deactivate();
}

// 圖形模式和 40 欄文字：可攜的部分畫進 iBmp，這裡只送有變的列
// Graphics and 40-column text: drawn into iBmp by the portable code; only changed rows are shown
TInt CEpocDos::Picture()
{
    TBool wide = iSize.iWidth >= KVirtW;
    TInt n, w = wide ? KVirtW : KVirtW / 2, h = iBarUp ? iBarY : iSize.iHeight, skip = 0;
    iPix = (TUint8*)iBmp->DataAddress();
    if (iKind == VK_TEXT40) {
        n = vid_text40(&iHost, iPix, KPitch, wide, iNarrow, &iY0, &iY1);
        TInt r = iCpu.m[0x49E];             // 放不下 25 列就跟著游標 / follow the cursor if 25 rows do not fit
        if (r < TP_ROWS && h < KVirtH) skip = Max(0, (r + 1) * KCellH - h);
        if (skip != iView.iY) { iView.iY = skip; iY0 = 0; iY1 = KVirtH; }
    } else n = vid_graphics(&iHost, iPix, KPitch, wide, Min(200, iSize.iHeight), &iY0, &iY1);
    iY0 = Max(iY0, skip);
    iY1 = Min(iY1, skip + h - iAt.iY);
    if (iY0 < iY1) {
        iGc->Activate(iWin);
        iGc->BitBlt(iAt + TPoint(0, iY0 - skip), iBmp, TRect(0, iY0, w, iY1));
        iGc->Deactivate();
        iWs.Flush();
    }
    return n;
}

// 看 DOS 的畫面有沒有變，有就更新。回傳畫了多少，0 = 沒有變（主迴圈用來判斷閒置）
// Updates the display from DOS video memory.  Returns how much was drawn; 0, nothing, helps the main loop see idling
TInt CEpocDos::Refresh()
{
    TInt kind = vid_kind(&iHost);
    if (kind != iKind) {                    // 換模式：清掉再全部重畫 / a new mode: clear and redraw it all
        iKind = kind;
        iView = TPoint(0, 0);
        iAt = kind == VK_TEXT80 ? TPoint(0, 0) :
              TPoint(iSize.iWidth >= KVirtW ? 0 : (iSize.iWidth - KVirtW / 2) / 2,
                     kind >= VK_GFX320 && iBarY > 200 ? (iBarY - 200) / 2 : 0);
        iPage.valid = iHost.video.valid = 0;
        iGc->Activate(iWin);
        iGc->Clear();
        iGc->Deactivate();
        iBarUp = ETrue;
        Bar();
    }
    if (kind != VK_TEXT80) return Picture();
    TInt r = iCpu.m[0x49E], c = iCpu.m[0x49D];
    TBool on = r < TP_ROWS && c < TP_COLS;
    iPix = (TUint8*)iBmp->DataAddress();
    iY0 = KVirtH;
    iY1 = 0;
    TInt n = tp_update(&iPage, vid_text(&iHost), on ? r * TP_COLS + c : -1, draw_cell, this);
    TPoint v(iView);
    if (on && iSize.iWidth < KVirtW) {      // 小螢幕跟著游標走 / small screens follow the cursor
        if (c * KCellW < v.iX) v.iX = Max(0, (c - 8) * KCellW);
        if ((c + 2) * KCellW > v.iX + iSize.iWidth) v.iX = Min(KVirtW - iSize.iWidth, (c + 10) * KCellW - iSize.iWidth);
    }
    if (on && iBarY < KVirtH) {
        if (r * KCellH < v.iY) v.iY = r * KCellH;
        if ((r + 1) * KCellH > v.iY + iBarY) v.iY = (r + 1) * KCellH - iBarY;
    }
    if (v != iView) { iView = v; iY0 = 0; iY1 = KVirtH; }
    Show(iY0, iY1);
    iWs.Flush();
    return n;
}

// ==================== 狀態列（第 26 列）/ the status row ====================
// Big5 文字 / Big5 text
void CEpocDos::BarText(const TUint8* aText, TInt aCol)
{
    for (; *aText && aCol < TP_COLS; aCol++, aText++) {
        TUint8* d = iPix + aCol * 2;
        if (IS_LEAD(aText[0]) && aCol < TP_COLS - 1) {
            const TUint8* g = Wide(FromBig5(aText[0], aText[1]));
            Half(d, g, 2, 0x70, EFalse);
            Half(d + 2, g + 1, 2, 0x70, EFalse);
            aText++; aCol++;
        } else Half(d, iNarrow + aText[0] * KCellH, 1, 0x70, EFalse);
    }
}

// 狀態列有三種內容：選單說明、輸入法的組字與候選字、一般提示與速度
// The status row shows one of three things: the menu keys, the input method's text and candidates, or hints and speed
void CEpocDos::Bar()
{
    TInt i, n, col = 0;
    if (Tall() && !iMenu && !(iImeOk && iIme.dos.chinese)) {    // 讓給圖形 / leave the room to the picture
        if (iBarUp) { iBarUp = EFalse; iHost.video.valid = 0; }
        return;
    }
    iBarUp = ETrue;
    iPix = (TUint8*)iBarBmp->DataAddress();
    for (i = 0; i < TP_COLS; i++) Half(iPix + i * 2, iNarrow + ' ' * KCellH, 1, 0x70, EFalse);
    if (iMenu) {
        // 「選單：a-z = Alt、1-0 = F1-F10、Tab = 框線、Esc = 結束」
        // 小螢幕用短的 / a shorter one on small screens
        if (iSize.iWidth < KVirtW) BarText((const TUint8*)"a-z=Alt+ 1-0=F1-10 Tab=\xAE\xD8\xBD\x75 Esc=\xB5\xB2\xA7\xF4", 0);
        else BarText((const TUint8*)" \xBF\xEF\xB3\xE6\xA1\x47 a-z = Alt+   1-0 = F1-F10   Tab = \xAE\xD8\xBD\x75   Enter = \xA4\xCF\xA5\xD5   Esc = \xB5\xB2\xA7\xF4", 0);
    } else if (iImeOk && iIme.dos.chinese) {
        dime_char32 cells[DOS_BARCELLS];
        dime_u8 attr[DOS_BARCELLS];
        const dime_char32* mark;
        TInt marks = dos_ime_mark(&iIme.dos, &mark), w;
        n = ep_bar(&iIme, cells, attr);
        for (i = 0; i < n + marks; i++) {
            TBool m = i >= n;
            if (i == n) col = Min(iSize.iWidth, KVirtW) / KCellW - iIme.dos.markcells;
            dime_char32 c = m ? mark[i - n] : cells[i];
            TUint at = !m && attr[i] == DOS_A_CUR ? 0x07 : 0x70;
            w = c < 0x80 ? 1 : 2;
            if (col + w > TP_COLS) break;
            if (w == 1) Half(iPix + col * 2, iNarrow + c * KCellH, 1, at, EFalse);
            else {
                const TUint8* g = Wide(c);
                Half(iPix + col * 2, g, 2, at, EFalse);
                Half(iPix + col * 2 + 2, g + 1, 2, at, EFalse);
            }
            col += w;
        }
    } else {
        // 「【英數】 Ctrl+Space 中文  Menu 選單」
        BarText((const TUint8*)"\xA1\x69\xAD\x5E\xBC\xC6\xA1\x6A Ctrl+Space \xA4\xA4\xA4\xE5", 0);
        if (iSize.iWidth >= KVirtW) BarText((const TUint8*)"Menu \xBF\xEF\xB3\xE6", 27);
        TBuf8<24> b;
        if (iPage.boxmode != BOX_AUTO) b.Append(iPage.boxmode == BOX_OFF ? _L8("BOX off  ") : _L8("SBCS  "));
        if (iMips) {
            b.AppendNum(iMips / 100);
            b.Append('.');
            b.Append('0' + iMips / 10 % 10);
            b.Append('0' + iMips % 10);
            b.Append(_L8(" MIPS"));
#ifdef EPOCDOS_PROFILE
            b.Append(' '); b.AppendNum((TInt)iDraw); iDraw = 0;
#endif
        }
        BarText(b.PtrZ(), Min(iSize.iWidth, KVirtW) / KCellW - 1 - b.Length());
    }
    iGc->Activate(iWin);
    iGc->BitBlt(TPoint(0, iBarY), iBarBmp);
    iGc->Deactivate();
    iWs.Flush();
}

// ==================== 輸入法 / input method ====================
// DIME 要讀表格時呼叫：從第 aT 個檔案的 aOff 處讀 aLen 位元組，0 = 成功。表格留在檔案裡，不佔記憶體
// Called by DIME for table data: aLen bytes at aOff of file aT, 0 on success.  Tables stay in their files
TInt CEpocDos::ReadTable(dime_u16 aT, dime_u32 aOff, dime_u16 aLen, void* aDst)
{
    if (aT >= iTabs || (TInt)(aOff + aLen) > iTabSize[aT]) return -1;
    TPtr8 p((TUint8*)aDst, aLen);
    TInt pos = (TInt)aOff;
    if (iTab[aT].Seek(ESeekStart, pos) != KErrNone || iTab[aT].Read(p, aLen) != KErrNone || p.Length() != aLen) return -1;
    return 0;
}

TBool CEpocDos::LoadTable(const TDesC& aName, TBool aAttach)
{
    if (iTabs >= KMaxTabs) return EFalse;
    RFile& f = iTab[iTabs];
    if (OpenData(f, aName, ETrue) != KErrNone) return EFalse;
    if (f.Size(iTabSize[iTabs]) != KErrNone) { f.Close(); return EFalse; }
    iTabs++;                                // dime_attach 會馬上讀 / dime_attach reads it at once
    if (aAttach && dime_attach(iCtx, (dime_u16)(iTabs - 1)) < 0) { iTabs--; f.Close(); return EFalse; }
    return ETrue;
}

// DIME.CFG 的格式同 DIMEPOP；/U 不理會（DOS 用 Big5）、/G 不需要
// DIME.CFG as for DIMEPOP; /U is ignored (DOS uses Big5) and /G is not needed
void CEpocDos::StartImeL()
{
    TBool phrase = ETrue, asdf = EFalse;
    TInt zylay = 0, mark = 0, n = 0, i = 0, j;
    TBuf<16> names[DIME_MAX_TABLES];
    RFile f;
    iEnv.read = ime_read;
    iEnv.can_output = ime_can_output;
    iEnv.user = this;
    iImeMem = User::AllocL(dime_ctx_size());
    iCtx = dime_init(iImeMem, dime_ctx_size(), &iEnv);
    if (!iCtx) User::Leave(KErrNoMemory);
    if (OpenData(f, _L("DIME.CFG"), ETrue) == KErrNone) {
        TBuf8<512> raw;
        f.Read(raw);
        f.Close();
        for (; i < raw.Length(); i = j + 1) {
            for (j = i; j < raw.Length() && raw[j] != '\n' && raw[j] != '\r'; j++) {}
            TPtrC8 line = raw.Mid(i, j - i);
            while (line.Length() && line[line.Length() - 1] == ' ') line.Set(line.Left(line.Length() - 1));
            if (!line.Length() || line[0] == '#') continue;
            if (line[0] == '/' && line.Length() >= 2) {
                TInt c = line[1] | 0x20, a = line.Length() == 3 ? line[2] : 0;
                if (c == 'n') phrase = EFalse;
                else if (c == 'a') asdf = ETrue;
                else if (c == 'm') mark = a == '2' ? 2 : 1;
                else if (c == 'k' && a >= '0' && a <= '2') zylay = a - '0';
            } else if (n < DIME_MAX_TABLES && line.Length() <= 16) names[n++].Copy(line);
        }
    }
    if (phrase && LoadTable(_L("PHRASE.DTB"), ETrue)) LoadTable(_L("ASSOC.DTB"), ETrue);
    for (i = 0; i < n; i++) LoadTable(names[i], ETrue);
    if (!dime_engine_count(iCtx)) User::Leave(KErrNotFound);
    ep_init(&iIme, iCtx, 0, ime_emit, this);
    if (!LoadTable(_L("CP950.DTB"), EFalse)) User::Leave(KErrNotFound);
    if (ep_set_encoder(&iIme, ime_read, this, (dime_u16)(iTabs - 1)) < 0) User::Leave(KErrCorrupt);
    iIme.dos.big5ui = (dime_u8)phrase;
    if (asdf) dos_ime_set_asdf(&iIme.dos);
    dos_ime_set_layout(&iIme.dos, (dime_u8)zylay);
    dos_ime_set_mark(&iIme.dos, mark, ime_can_output, this);
    iIme.dos.chinese = 0;
    iImeOk = ETrue;
}

// 輸入法送出文字：這裡已是 Big5 位元組，當成一串按鍵交給 DOS
// The input method commits text: already Big5 bytes here, handed to DOS as keystrokes
void CEpocDos::Emit(const ep_event* aEv)
{
    if (aEv->op != EP_CHANGED || !aEv->confirmed) return;
    TUint8 b[EP_BUF + 1];
    TInt i;
    for (i = 0; i < aEv->len && i < EP_BUF; i++) b[i] = (TUint8)aEv->text[i];
    b[i] = 0;
    hc_text(&iHost, b);
}

// ==================== 按鍵 / keys ====================
// a-z 的掃描碼 / scan codes of a-z
static const TUint8 KAlpha[26] = { 0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
                                   0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C };
// ASCII 字元 -> PC 鍵盤掃描碼；punct 是「字元、掃描碼」成對排列
// ASCII to PC scan code; punct holds pairs of character and scan code
static TUint AsciiScan(TUint aC)
{
    static const TUint8 punct[] = "-\x0C=\x0D[\x1A]\x1B;\x27'\x28`\x29\\\x2B,\x33.\x34/\x35 \x39";
    TUint l = aC | 0x20;
    if (l >= 'a' && l <= 'z') return KAlpha[l - 'a'];
    if (aC >= '1' && aC <= '9') return aC - '1' + 2;
    if (aC == '0') return 0x0B;
    for (TInt i = 0; punct[i]; i += 2) if (punct[i] == aC) return punct[i + 1];
    return 0;
}

// 非字元鍵：用掃描碼判斷，ER3 到 ER5 都一樣 / by scan code, the same on ER3 to ER5
static TInt StdKey(const TKeyEvent& aKey)
{
    TInt s = aKey.iScanCode;
    if (aKey.iModifiers & EModifierFunc) {
        if (s == EStdKeyUpArrow) return EStdKeyPageUp;
        if (s == EStdKeyDownArrow) return EStdKeyPageDown;
        if (s == EStdKeyLeftArrow) return EStdKeyHome;
        if (s == EStdKeyRightArrow) return EStdKeyEnd;
    }
    if (s == EStdKeyBackspace && aKey.iModifiers & EModifierShift) return EStdKeyDelete;
    return s;
}

// 非字元鍵：EPOC 鍵碼、BIOS 的 AH:AL、按著 Ctrl 時的 AH:AL、DIME 的鍵碼
// Non-character keys: the EPOC key, AH:AL of the BIOS, AH:AL with Ctrl, and the DIME key
struct TKeyMap { TUint8 iStd; TUint16 iBios, iCtrl, iDime; };
static const TKeyMap KKeys[] = {
    { EStdKeyUpArrow, 0x4800, 0x8D00, EP_K_UP },       { EStdKeyDownArrow, 0x5000, 0x9100, EP_K_DOWN },
    { EStdKeyLeftArrow, 0x4B00, 0x7300, EP_K_LEFT },   { EStdKeyRightArrow, 0x4D00, 0x7400, EP_K_RIGHT },
    { EStdKeyHome, 0x4700, 0x7700, EP_K_HOME },        { EStdKeyEnd, 0x4F00, 0x7500, EP_K_END },
    { EStdKeyPageUp, 0x4900, 0x8400, EP_K_PGUP },      { EStdKeyPageDown, 0x5100, 0x7600, EP_K_PGDN },
    { EStdKeyInsert, 0x5200, 0x9200, EP_K_INS },       { EStdKeyDelete, 0x5300, 0x9300, EP_K_DEL },
    { EStdKeyEscape, 0x011B, 0x011B, EP_K_ESC },       { EStdKeyBackspace, 0x0E08, 0x0E7F, EP_K_BKSP },
    { EStdKeyEnter, 0x1C0D, 0x1C0A, EP_K_ENTER },      { EStdKeyTab, 0x0F09, 0x9400, EP_K_TAB } };

// 沒有實體鍵的按鍵：按下、字元、放開 / a key without a physical one: make, character, break
void CEpocDos::Press(TUint aBios, TBool aAlt)
{
    if (aAlt) hc_scan(&iHost, 0x38, 1);
    hc_scan(&iHost, (u8)(aBios >> 8), 1);
    hc_key(&iHost, (u16)aBios);
    // 先放開 Alt：FreeDOS EDIT 看到最後是放開 Alt，會打開選單
    // Alt goes up first: FreeDOS EDIT opens its menu when an Alt release comes last
    if (aAlt) hc_scan(&iHost, 0x38, 2);
    hc_scan(&iHost, (u8)(aBios >> 8), aAlt ? 0 : 2);
}

// 實體鍵的按下和放開；程式沒有接鍵盤中斷時 hc_scan 不作用
// A physical key going down or up; hc_scan does nothing unless a program hooks the interrupt
void CEpocDos::Raw(const TKeyEvent& aKey, TBool aDown)
{
    TInt s = aKey.iScanCode;
    TUint x = 0, i;
    if (aDown && iMenu) return;
    switch (s) {
    case EStdKeyLeftShift: x = 0x2A; break;
    case EStdKeyRightShift: x = 0x36; break;
    case EStdKeyLeftCtrl: case EStdKeyRightCtrl: x = 0x1D; break;
    case EStdKeyLeftFunc: case EStdKeyRightFunc: x = 0x38; break;
    case EStdKeySpace: x = 0x39; break;
    case EStdKeyComma: x = 0x33; break;
    case EStdKeyFullStop: x = 0x34; break;
    case EStdKeyForwardSlash: x = 0x35; break;
    case EStdKeyBackSlash: x = 0x2B; break;
    case EStdKeySemiColon: x = 0x27; break;
    case EStdKeySingleQuote: x = 0x28; break;
    case EStdKeyMinus: x = 0x0C; break;
    case EStdKeyEquals: x = 0x0D; break;
    default:
        for (i = 0; i < sizeof(KKeys) / sizeof(KKeys[0]); i++) if (KKeys[i].iStd == s) x = KKeys[i].iBios >> 8;
        if (!x && ((s >= '0' && s <= '9') || (s >= 'A' && s <= 'Z'))) x = AsciiScan(s);
    }
    iBusy = User::TickCount();
    hc_scan(&iHost, (u8)x, aDown);
}

// 按過 Menu 之後的那一鍵：PDA 沒有 F1-F10 和 Alt，都從這裡輸入
// The key after Menu: a PDA has no F1-F10 or Alt, so they are entered here
void CEpocDos::MenuKey(const TKeyEvent& aKey)
{
    TInt s = aKey.iScanCode, c = aKey.iCode;
    iMenu = EFalse;
    if (s == EStdKeyMenu) Press(0x4400);
    else if (s == EStdKeyEscape) iQuit = ETrue;
    else if (s == EStdKeyTab) {
        iPage.boxmode = iPage.boxmode == BOX_AUTO ? BOX_SBCS : iPage.boxmode == BOX_SBCS ? BOX_OFF : BOX_AUTO;
        iPage.valid = 0;
    } else if (s >= '1' && s <= '9') Press((0x3B + s - '1') << 8);
    else if (s == '0') Press(0x4400);
    else if (s == EStdKeyEnter) {
        iHost.video.invert[iKind == VK_GFX640] ^= 1;
        iHost.video.valid = 0;
    }
    else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') {
        // 有些程式（FreeDOS EDIT）還會看 Alt 的旗標；讀走按鍵一會兒後才放開
        // Some programs, FreeDOS EDIT among them, also look at the Alt flag; released shortly after
        iCpu.m[0x417] = 8;
        iAlt = User::TickCount() | 1;
        Press(KAlpha[(c | 0x20) - 'a'] << 8, ETrue);
    }
}

// 一般按鍵。順序：選單、中英切換、輸入法，輸入法不要的才交給 DOS。m[0x417] 是 BIOS 的 Shift、Ctrl、Alt 旗標
// An ordinary key: the menu, the Chinese toggle and the input method in turn, and DOS gets what they do not use.
// m[0x417] holds the BIOS flags for Shift, Ctrl and Alt
void CEpocDos::Key(const TKeyEvent& aKey)
{
    TUint mod = aKey.iModifiers, i;
    iBusy = User::TickCount();
    TBool ctrl = (mod & EModifierCtrl) != 0;
    TInt s = StdKey(aKey);
    iAlt = 0;
    iCpu.m[0x417] = (u8)((mod & EModifierShift ? 2 : 0) | (ctrl ? 4 : 0));
    if (iMenu) { MenuKey(aKey); Bar(); return; }
    if (s == EStdKeyMenu) { iMenu = ETrue; Bar(); return; }
    if (ctrl && s == EStdKeySpace) {        // 中英切換 / Chinese on and off
        if (iImeOk) {
            if (iIme.dos.chinese) ep_deactivate(&iIme);
            iIme.dos.chinese ^= 1;
            Bar();
        }
        return;
    }
    TUint code = aKey.iCode < 0x80 ? aKey.iCode : 0, bios = 0, dime = code;
    for (i = 0; i < sizeof(KKeys) / sizeof(KKeys[0]); i++)
        if (KKeys[i].iStd == s) { bios = ctrl ? KKeys[i].iCtrl : KKeys[i].iBios; dime = KKeys[i].iDime; code = 0; break; }
    if (code) bios = AsciiScan(code < 0x20 ? code + 0x60 : code) << 8 | code;
    if (iImeOk && iIme.dos.chinese && dime) {
        unsigned m = (mod & EModifierShift ? EP_SHIFT : 0) | (ctrl ? EP_CTRL : 0) | (mod & EModifierFunc ? EP_FUNC : 0);
        TBool used = EFalse;
        dime = ep_symbol(&iIme, dime, &m, aKey.iScanCode);
        if (dime) used = ep_key(&iIme, dime, m);
        Bar();
        if (used) return;
    }
    if (bios) hc_key(&iHost, (u16)bios);
}

// 處理所有等著的視窗事件，不會停下來等 / handles all window events waiting, without blocking
void CEpocDos::Events()
{
    while (iEvent != KRequestPending) {
        User::WaitForRequest(iEvent);
        TWsEvent e;
        iWs.GetEvent(e);
        if (e.Type() == EEventKey) Key(*e.Key());
        else if (e.Type() == EEventKeyDown) Raw(*e.Key(), ETrue);
        else if (e.Type() == EEventKeyUp) Raw(*e.Key(), EFalse);
        iWs.EventReady(&iEvent);
    }
}

// ==================== 主迴圈 / main loop ====================
// 不用主動物件，自己輪流做：處理按鍵、執行一段指令、必要時重畫、沒事時睡覺省電。TickCount 每秒 64 次
// No active objects; a plain loop: keys, a slice of instructions, redrawing when due, sleeping when idle to save power.
// TickCount runs at 64 a second
void CEpocDos::RunL()
{
    TUint shown = User::TickCount(), mark = shown, base = 0;
    TInt slept = 0;
    Bar();
    iWs.EventReady(&iEvent);
    while (!iQuit) {
        Events();
        if (hc_waiting(&iHost)) { if (iAlt) iAlt = User::TickCount() | 1; }
        else if (iAlt && User::TickCount() - iAlt > 20) { iCpu.m[0x417] = 0; iAlt = 0; }
        iHost.idle = 0;
        hc_pump(&iHost);
        if (!cpu_run(&iCpu, KSlice)) break;
        TUint now = User::TickCount();
        // 閒置：一直在問有沒有按鍵，而且一陣子沒有按鍵、磁碟存取和畫面變化。提示字元問得很密，
        // 0.1 秒就算；EDIT 等程式問得疏，和邊算邊看按鍵的程式分不出來，等 1 秒，也睡得少一點。
        // Idle: polling the keyboard with no key, disk access or screen change for a while.  The
        // prompt polls hard, so 0.1 s is enough; EDIT and the like poll less, as does a program
        // checking for a key while it computes, so wait 1 s and sleep less.
        TInt polls = iHost.idle;
        if (now - shown >= (iKind < VK_GFX320 ? 6u : 3u) || (polls >= 20 && now - shown >= 2)) {
            if (Refresh()) iBusy = now;
            shown = User::TickCount();
#ifdef EPOCDOS_PROFILE
            iDraw += shown - now;
#endif
        }
        // 圖形模式：遊戲常邊等時間邊看按鍵，所以同樣等久一點 / games poll while timing a frame
        TBool hard = polls >= 16 && iKind < VK_GFX320, idle = polls >= 4 && now - iBusy >= (hard ? 6u : 64u);
        if (now - mark - slept >= 64) {                 // 約 1 秒的執行時間 / about 1 s of run time
            TInt mips = (iCpu.total - base) / 100 * 64 / (now - mark - slept) / 100;
            if (mips > 9) iHost.frame = mips * 166;     // 每秒約 60 個畫面 / about 60 frames a second
            if (mips != iMips) { iMips = mips; if (!iMenu && !iIme.dos.chinese) Bar(); }
            mark = now; slept = 0; base = iCpu.total;
        }
        if (idle && !hc_waiting(&iHost)) {             // 睡到有按鍵或下一個計時 / sleep until a key or a tick
            TRequestStatus t;
            iTimer.After(t, hard ? 50000 : 20000);
            User::WaitForRequest(iEvent, t);
            if (t == KRequestPending) {
                iTimer.Cancel();
                User::WaitForRequest(t);
                // iEvent 的訊號已經收掉，補回去給 Events() / give back the signal for Events()
                TRequestStatus* p = &iEvent;
                TInt r = iEvent.Int();
                iEvent = KRequestPending;
                User::RequestComplete(p, r);
            }
            iCpu.pending = 1;                           // 讓 DOS 的時鐘跟上 / let the DOS clock catch up
            slept += User::TickCount() - now;
        }
    }
}

// ==================== 設定 / settings ====================
// aPath：完整路徑、\\ 開頭（程式所在的磁碟），或相對於程式目錄
// aPath: a full path, one starting with a backslash (our drive), or relative to our directory
void CEpocDos::Mount(TInt aLetter, const TDesC& aPath)
{
    TFileName p;
    if (aPath.Length() < 2 || aPath[1] != ':') p = aPath.Length() && aPath[0] == '\\' ? iDir.Left(2) : iDir.Left(iDir.Length());
    if (p.Length() + aPath.Length() + 2 > p.MaxLength()) return;
    p.Append(aPath);
    if (p[p.Length() - 1] != '\\') p.Append('\\');
    if (p.Length() > 3) iFs.MkDirAll(p);        // 沒有就建立 / create it if missing
    hf_mount(&iHost, aLetter, (const char*)p.PtrZ());
}

// EPOCDOS.CFG：一行一台，例如 C=C 或 D=\\ 或 E=C:\\Documents；# 開頭是註解
// 沒有這個檔案時，C: 是程式旁邊的 C 資料夾
// One drive per line, as above; # starts a comment.  Without the file, C: is the folder C beside us
void CEpocDos::LoadConfig()
{
    RFile f;
    TBuf8<512> raw;
    iHost.fs.sep = '\\';
    if (OpenData(f, _L("EPOCDOS.CFG")) != KErrNone) { Mount('C', _L("C")); return; }
    f.Read(raw);
    f.Close();
    for (TInt i = 0, j; i < raw.Length(); i = j + 1) {
        for (j = i; j < raw.Length() && raw[j] != '\n' && raw[j] != '\r'; j++) {}
        TPtrC8 line = raw.Mid(i, j - i);
        while (line.Length() && line[line.Length() - 1] == ' ') line.Set(line.Left(line.Length() - 1));
        if (line.Length() > 2 && line[1] == '=' && (line[0] | 0x20) >= 'c' && (line[0] | 0x20) <= 'z') Mount(line[0], line.Mid(2));
    }
}

// ==================== 建構 / construction ====================
// 順序：檔案伺服器、視窗、點陣圖、字型、DOS 記憶體與 BIOS、磁片、最後是輸入法。缺少的必要檔案由 E32Main 提示
// In order: file server, window, bitmaps, fonts, DOS memory and BIOS, floppy, and last the input method.  E32Main
// reports a required file that is missing
void CEpocDos::ConstructL()
{
    TInt len = 0, i, b;
    User::LeaveIfError(iFs.Connect());
    TParsePtrC parse(RProcess().FileName());
    iDir = parse.DriveAndPath();
    iFontId = iFontId7 = -1;
    for (i = 0; i < 256; i++) {
        TUint m = 0;
        for (b = 0; b < 8; b++) if (i & 0x80 >> b) m |= 3 << 2 * b;
        iExpand[i] = (TUint16)m;
    }
    User::LeaveIfError(iWs.Connect());
    iDev = new(ELeave) CWsScreenDevice(iWs);
    User::LeaveIfError(iDev->Construct());
    User::LeaveIfError(iDev->CreateContext(iGc));
    iWg = RWindowGroup(iWs);
    User::LeaveIfError(iWg.Construct(1));
    iWg.SetName(_L("EPOCDOS"));
    iWin = RBackedUpWindow(iWs);
    User::LeaveIfError(iWin.Construct(iWg, EGray4, 2));
    iSize = iDev->SizeInPixels();
    iWin.SetPosition(TPoint(0, 0));
    User::LeaveIfError(iWin.SetSizeErr(iSize));
    iWin.Activate();
    iBarY = iSize.iHeight - KCellH;
    iBmp = new(ELeave) CFbsBitmap;
    User::LeaveIfError(iBmp->Create(TSize(KVirtW, KVirtH), EGray4));
    iBarBmp = new(ELeave) CFbsBitmap;
    User::LeaveIfError(iBarBmp->Create(TSize(KVirtW, KCellH), EGray4));

    TUint8* f = SlurpL(_L("EPOCDOS.FNT"), len);
    if (!f || len < 256 * KCellH) { User::Free(f); User::Leave(KErrNotFound); }
    iNarrow = f;
    TBool font8 = len >= 256 * (KCellH + 8);     // 圖形模式的 8x8 字型 / the 8x8 font for graphics
    iBig5 = SlurpL(_L("DTRE.CP"), len);
    if (iBig5 && len < DTRE_CP_HDR + (iBig5[7] - iBig5[6] + 1) * DTRE_CP_TRAILS * 2) { User::Free(iBig5); iBig5 = NULL; }
    iFace = OpenFont(_L("DTRE09.GDR"), iFont, iFontId);
    iSmall = OpenFont(_L("DTRE07.GDR"), iFont7, iFontId7);
    if (!iFace) { iFace = iSmall; iSmall = NULL; }
    if (iFace) {
        iFace->SetBorrow(iSmall);
        // 用「國」找出漢字墨跡的位置，把它放進 9 點高的格子 / fit the ink of U+570B in the 9-pixel cell
        TUint8* d;
        TCharacterMetrics m = ((CFontPeek*)(iFont ? iFont : iFont7))->Bitmap()->CharacterMetrics(0x570B, d);
        iTop = iFace->Ascent() - m.iAscentInPixels - (KCellH - m.iHeightInPixels) / 2;
    }

    // 1 MB 超過 EXE 預設的堆積上限，所以另開一塊 / over the default heap limit of an EXE
    User::LeaveIfError(iChunk.CreateLocal(CPU_MEM + 16, CPU_MEM + 16));
    Mem::FillZ(iChunk.Base(), CPU_MEM + 16);
    cpu_init(&iCpu, iChunk.Base(), &iHost);
    tp_init(&iPage);
    hc_init(&iHost, &iCpu, &iPage);
    iHost.user = this;
    LoadConfig();
    TUint8* bios = SlurpL(_L("EPOCDOS.BIO"), len);
    if (!bios) User::Leave(KErrNotFound);
    hc_boot(&iHost, bios, len);
    if (font8) vid_font(&iHost, iNarrow + 256 * KCellH);
    User::Free(bios);
    TFileName img(iDir);
    img.Append(_L("DOS.IMG"));
    TInt err = iImage.Open(iFs, img, EFileRead | EFileWrite | EFileShareExclusive);
    if (err != KErrNone) err = iImage.Open(iFs, img, EFileRead | EFileShareReadersOnly);
    if (err == KErrNotFound) err = KErrPathNotFound;    // 另外提示 / has its own message
    User::LeaveIfError(err);
    iImageOpen = ETrue;
    User::LeaveIfError(iTimer.CreateLocal());
    TRAP(err, StartImeL());                 // 沒有 DIME 的檔案就只有英數 / without DIME's files, no Chinese input
}

// ConstructL 可能中途失敗，所以每一項都要能在沒建立時釋放
// ConstructL may have failed half way, so every item must be safe to release when it was never made
CEpocDos::~CEpocDos()
{
    for (TInt i = 0; i < iTabs; i++) iTab[i].Close();
    User::Free(iImeMem);
    for (TInt k = 0; k < KMaxFiles; k++) if (iFileUsed[k]) iFile[k].Close();
    if (iImageOpen) iImage.Close();
    iTimer.Close();
    delete iFace;
    delete iSmall;
    if (iFont) iDev->ReleaseFont(iFont);
    if (iFont7) iDev->ReleaseFont(iFont7);
    if (iFontId != -1) iDev->RemoveFile(iFontId);
    if (iFontId7 != -1) iDev->RemoveFile(iFontId7);
    User::Free(iNarrow);
    User::Free(iBig5);
    delete iBmp;
    delete iBarBmp;
    delete iGc;
    iWin.Close();
    iWg.Close();
    delete iDev;
    iWs.Close();
    iChunk.Close();
    iFs.Close();
}

LOCAL_C void MainL()
{
    CEpocDos* app = new(ELeave) CEpocDos;
    CleanupStack::PushL(app);
    app->ConstructL();
    app->RunL();
    CleanupStack::PopAndDestroy();          // app
}

GLDEF_C TInt E32Main()
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    TRAPD(err, MainL());
    if (err == KErrPathNotFound) User::InfoPrint(_L("EPOCDOS: DOS.IMG not found"));
    else if (err == KErrNotFound) User::InfoPrint(_L("EPOCDOS: a file is missing"));
    else if (err == KErrNoMemory) User::InfoPrint(_L("EPOCDOS: not enough memory"));
    else if (err) User::InfoPrint(_L("EPOCDOS: cannot start"));
    delete cleanup;
    return err;
}
