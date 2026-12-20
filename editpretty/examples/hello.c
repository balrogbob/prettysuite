/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
#include <math.h>
#include <stdio.h>

static double average(const double *values, int count)
{
    double sum = 0.0;
    for (int i = 0; i < count; i++) {
        sum += values[i];
    }
    return count > 0 ? sum / count : 0.0;
}

int main(void)
{
    const double samples[] = { 3.5, 7.0, 9.5, 12.0 };
    int count = (int)(sizeof(samples) / sizeof(samples[0]));
    double mean = average(samples, count);

    printf("Hello from editpretty!\n");
    printf("mean of %d samples = %.2f, sqrt(mean) = %.3f\n",
           count, mean, sqrt(mean));
    return 0;
}
