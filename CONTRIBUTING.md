<!-- SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent -->
# 參與貢獻 / Contributing

## 簽署 / Sign-off（DCO）
每個 commit 都要有 `Signed-off-by:`（`git commit -s`），表示你同意 [DCO](DCO) 的聲明。
Every commit needs a `Signed-off-by:` line (`git commit -s`) certifying the [DCO](DCO).

## 授權 / License
- 貢獻以 `Apache-2.0 OR BSD-2-Clause-Patent` 授權；新檔案開頭請加 SPDX 標頭，不能加的列在 `REUSE.toml`，用 `reuse lint` 檢查。
  Contributions are dual-licensed as above; start every new file with the SPDX line, or list it in `REUSE.toml`.
- 不要提交 ROM、磁碟映像、字型或 DOS 程式。Do not commit ROM images, disk images, fonts or DOS programs.

## 程式 / Code
- `src/` 是 C89，不呼叫平台 API、不用 `malloc`，狀態放在結構裡。`src/` is C89 with no platform calls and no `malloc`.
- 註解同時寫正體中文和英文，中文在前；`README.md`（英文）和 `README.zh-TW.md` 要一起更新。
  Write comments in Traditional Chinese and English, Chinese first; update `README.md` (English) and `README.zh-TW.md` together.
- `src/cpu86arm.c` 是產生的，要改 `tools/mkarm.py`；只能用 ARMv3 指令，並且要和 `src/cpu86.c` 行為一致。
  `src/cpu86arm.c` is generated: edit `tools/mkarm.py`, use ARMv3 only, and keep it in step with `src/cpu86.c`.

## 送出前 / Before sending
    make test
動到 CPU 核心時，另外執行 `make cputest SST=…` 和 `make armtest`。
After touching the CPU core, also run `make cputest SST=…` and `make armtest`.
