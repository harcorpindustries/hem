/*
 * E^2 time sums on the CPU (hem_solver_accumulate_e2 / hem_solver_read_e2) against the sum of
 * the fields read back after every step; tests/gpu/test_reduce.c runs the same case on a GPU.
 */
#include "e2_cases.h"

static void test_cpu(void) {
    e2_check(HEM_BACKEND_CPU);
}

int main(void) {
    RUN_TEST(test_cpu);
    return TEST_EXIT();
}
