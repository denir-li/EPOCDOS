/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* ER5 的 EXE 不連結 C 函式庫；memcpy、memset 在 EUSER，其他三個在 EpocDos.cpp
   No C library here: memcpy and memset are in EUSER, the rest in EpocDos.cpp */
#ifndef EPOCDOS_STRING_H
#define EPOCDOS_STRING_H
typedef unsigned int epocdos_size;
#ifdef __cplusplus
extern "C" {
#endif
void *memcpy(void *d, const void *s, epocdos_size n);
void *memset(void *d, int c, epocdos_size n);
void *memmove(void *d, const void *s, epocdos_size n);
int memcmp(const void *a, const void *b, epocdos_size n);
epocdos_size strlen(const char *s);
char *strcpy(char *d, const char *s);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
#ifdef __cplusplus
}
#endif
#endif
