#include <captionfx/surface.hpp>

#include <gtest/gtest.h>

using namespace captionfx;

TEST(Surface, FillRectIsAntiAliased) {
  Surface s(10, 4);
  s.fill_rect(2.5f, 0.0f, 5.0f, 4.0f, {1, 1, 1});
  EXPECT_FLOAT_EQ(s.at(1, 0).a, 0.0f);
  EXPECT_NEAR(s.at(2, 0).a, 0.5f, 1e-5f);
  EXPECT_FLOAT_EQ(s.at(3, 0).a, 1.0f);
  EXPECT_FLOAT_EQ(s.at(5, 0).a, 0.0f);
}

TEST(Surface, DrawingOutsideIsClipped) {
  Surface s(8, 8);
  s.fill_rect(-100, -100, 100, 100, {1, 0, 0});
  s.draw_line(-50, -50, 50, 50, 3, {0, 1, 0});
  s.soft_dot(-5, 4, 3, {0, 0, 1});
  EXPECT_FLOAT_EQ(s.at(7, 7).a, 1.0f);
}

TEST(Surface, ShiftMovesContent) {
  Surface s(4, 1);
  s.at(0, 0) = {1, 1, 1, 1};
  s.shift(2, 0);
  EXPECT_FLOAT_EQ(s.at(0, 0).a, 0.0f);
  EXPECT_FLOAT_EQ(s.at(2, 0).a, 1.0f);
}

TEST(Surface, ScaleFadesAndFlushesTinyValues) {
  Surface s(1, 1);
  s.at(0, 0) = {0.5f, 0.5f, 0.5f, 0.5f};
  s.scale(0.5f);
  EXPECT_FLOAT_EQ(s.at(0, 0).a, 0.25f);
  for (int i = 0; i < 16; ++i) s.scale(0.5f);  // flushing happens every 16th call
  EXPECT_EQ(s.at(0, 0).a, 0.0f);
}

TEST(Surface, Argb32IsPremultipliedAndClamped) {
  Surface s(2, 1);
  s.at(0, 0) = {1, 0, 0, 1};
  s.at(1, 0) = {0.9f, 0.0f, 0.0f, 0.5f};  // colour > alpha must be clamped
  std::vector<std::uint32_t> out(2);
  s.to_argb32(out, 1.0f);
  EXPECT_EQ(out[0], 0xffff0000u);
  EXPECT_EQ(out[1] >> 24, 128u);
  EXPECT_LE((out[1] >> 16) & 0xff, out[1] >> 24);
  s.to_argb32(out, 0.5f);
  EXPECT_EQ(out[0] >> 24, 128u);
}

TEST(Surface, BlurSpreadsMask) {
  AlphaMask m;
  m.width = m.height = 1;
  m.data = {255};
  const AlphaMask b = blur_mask(m, 1, 3);
  EXPECT_EQ(b.width, 7);
  EXPECT_GT(b.data[3 * 7 + 4], 0);
  EXPECT_LT(b.data[3 * 7 + 3], 255);
}
