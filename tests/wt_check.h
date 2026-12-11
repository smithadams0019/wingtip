/*
 * wt_check.h - the smallest test harness that does the job: each CHECK prints the
 * failing expression with file:line and counts; main returns non-zero on any failure.
 */
#ifndef WT_CHECK_H
#define WT_CHECK_H

#include <math.h>
#include <stdio.h>

static int wt_checks, wt_fails;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        wt_checks++;                                                                     \
        if (!(cond)) {                                                                   \
            wt_fails++;                                                                  \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                                \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                            \
    do {                                                                                 \
        double wt_a_ = (double)(a), wt_b_ = (double)(b);                                 \
        wt_checks++;                                                                     \
        if (!(fabs(wt_a_ - wt_b_) <= (tol))) {                                           \
            wt_fails++;                                                                  \
            fprintf(stderr, "%s:%d: CHECK_NEAR failed: %s = %.9g, expected %.9g +/- %g\n", \
                    __FILE__, __LINE__, #a, wt_a_, wt_b_, (double)(tol));                \
        }                                                                                \
    } while (0)

#define CHECK_DONE(name)                                                                 \
    do {                                                                                 \
        printf("%s: %d checks, %d failed\n", name, wt_checks, wt_fails);                 \
        return wt_fails ? 1 : 0;                                                         \
    } while (0)

#endif
