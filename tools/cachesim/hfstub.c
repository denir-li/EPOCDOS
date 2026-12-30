/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 資料夾磁碟機的空殼 / stub for the folder drives */
struct Host;int hf_int21(void*h){return 0;}int hf_int2f(void*h){return 0;}void hf_init(void*h){}void hf_reset(void*h){}int hf_boot(void*h){return 0;}
