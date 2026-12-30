/* 猜數字 / guess the number (1-100) */
#include <stdio.h>
#include <stdlib.h>

/* BIOS 時刻，當亂數種子 / the BIOS clock as a seed */
extern unsigned _rax, _rbx, _rcx, _rdx;

int ticks()
{
    _rax = 0;
    _doint(0x1A);
    return _rdx;
}

int main()
{
    char line[80];
    int answer, guess, count;

    srand(ticks());
    answer = rand() % 100 + 1;
    count = 0;
    printf("猜一個 1 到 100 的數字\n");
    do {
        printf("你猜：");
        if (gets(line) == 0) return 0;
        printf("\n");
        guess = atoi(line);
        count++;
        if (guess < answer) printf("太小了\n");
        else if (guess > answer) printf("太大了\n");
    } while (guess != answer);
    /* 「功」的第二位元組是反斜線，後面要多打一個 */
    /* the second byte of that character is a backslash, so type one more */
    printf("成功\\！一共猜了 %d 次\n", count);
    return 0;
}
