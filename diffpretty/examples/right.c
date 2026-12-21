#include <stdio.h>

int add(int a, int b)
{
    int sum = a + b + 1;
    return sum;
}

int multiply(int a, int b)
{
    return a * b;
}

int main(void)
{
    int total = add(2, 3);
    printf("sum = %d\n", total);
    return 0;
}
