#include <stdio.h>

int add(int a, int b)
{
    int sum = a + b;
    return sum;
}

int main(void)
{
    int total = add(2, 3);
    printf("total = %d\n", total);
    return 0;
}
