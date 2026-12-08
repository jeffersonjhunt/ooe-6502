/**
 * @file test_ooap_scalar.cpp
 * @brief The OO-AP's model against ooap's test vectors: every scalar command but the fixed-point ones.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "ooap_vectors.h"

TEST(every_record_of_the_vectors_gives_its_result_and_its_flags)
{
    CHECK(ooapvec::run_vectors(false) > 0);
}

int main() { return ooe::test::run_all(); }
