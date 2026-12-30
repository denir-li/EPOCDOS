/* CGA 320x200 四色圖形，按任意鍵結束 / four-colour graphics, any key ends */
#include <stdio.h>

/* _doint(n) 用這些變數當暫存器，呼叫中斷 n / _doint(n) calls interrupt n with these as registers */
extern unsigned _rax, _rbx, _rcx, _rdx;

int plot(x, y, colour)
int x, y, colour;
{
    if (x < 0 || x > 319 || y < 0 || y > 199) return 0;
    _rax = 0x0C00 + colour;
    _rbx = 0;
    _rcx = x;
    _rdx = y;
    _doint(0x10);
    return 0;
}

/* 只用整數畫圓 / a circle with integers only */
int circle(cx, cy, r, colour)
int cx, cy, r, colour;
{
    int x, y, d;

    x = r; y = 0; d = 1 - r;
    while (x >= y) {
        plot(cx + x, cy + y, colour); plot(cx - x, cy + y, colour);
        plot(cx + x, cy - y, colour); plot(cx - x, cy - y, colour);
        plot(cx + y, cy + x, colour); plot(cx - y, cy + x, colour);
        plot(cx + y, cy - x, colour); plot(cx - y, cy - x, colour);
        y++;
        if (d < 0) d += 2 * y + 1;
        else { x--; d += 2 * (y - x) + 1; }
    }
    return 0;
}

int main()
{
    int i;

    _rax = 0x0004;                  /* 模式 4 / mode 4 */
    _doint(0x10);
    for (i = 0; i < 12; i++) {
        circle(100 + i * 10, 100, 80 - i * 4, i % 3 + 1);
        circle(220 - i * 10, 100, 80 - i * 4, i % 3 + 1);
    }
    _rax = 0x0000;                  /* 等按鍵 / wait for a key */
    _doint(0x16);
    _rax = 0x0003;                  /* 回到文字 / back to text */
    _doint(0x10);
    return 0;
}
