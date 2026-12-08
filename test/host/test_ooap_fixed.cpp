/**
 * @file test_ooap_fixed.cpp
 * @brief The OO-AP's model against ooap's test vectors: the fixed-point commands.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "ooap_vectors.h"

TEST(every_record_of_the_vectors_gives_its_result_and_its_flags)
{
    CHECK(ooapvec::run_vectors(true) > 0);
}

int main() { return ooe::test::run_all(); }
