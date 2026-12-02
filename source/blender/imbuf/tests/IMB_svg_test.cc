/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <cstdint>
#include <new>

#include "testing/testing.h"

#include "BKE_gtest_base.hh"

namespace blender::imbuf::tests {

class ImBufSVGTest : public bke::BlenderGTestBase {};

static int new_handler_calls = 0;

static void counting_new_handler()
{
  new_handler_calls++;
  std::set_new_handler(nullptr);
}

/* Unpatched, the ThorVG library replaces the new and delete functions. This test fails if the
 * patch `thorvg.diff` is not applied. */
TEST_F(ImBufSVGTest, failed_global_new_throws)
{
  /* Volatile so the compiler can't reason about the allocation. */
  volatile size_t huge_impossible_size = SIZE_MAX / 2;

  new_handler_calls = 0;
  std::set_new_handler(counting_new_handler);
  /* An impossibly large allocation should throw std::bad_alloc */
  void *ptr = nullptr;
  EXPECT_THROW(ptr = ::operator new(huge_impossible_size), std::bad_alloc);
  std::set_new_handler(nullptr);
  ::operator delete(ptr);

  EXPECT_EQ(new_handler_calls, 1);
}

}  // namespace blender::imbuf::tests
