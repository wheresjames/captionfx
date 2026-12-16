#include <captionfx/protocol.hpp>

#include <gtest/gtest.h>

using namespace captionfx;

namespace {
using Kind = ShellMessage::Kind;
}

TEST(ShellMessages, LinesArriveInAnyPieces) {
  ShellMessages p;
  const std::string all = "done 2\nwidget-done 1\nwidget-rect 10 -20 360 48\ncaps widget other\ncommand settings\n";
  std::vector<ShellMessage> got;
  for (char c : all)  // one byte at a time
    for (auto& m : p.feed(std::string_view(&c, 1))) got.push_back(m);
  ASSERT_EQ(got.size(), 5u);
  EXPECT_EQ(got[0].kind, Kind::Done);
  EXPECT_EQ(got[0].slot, 2);
  EXPECT_EQ(got[1].kind, Kind::WidgetDone);
  EXPECT_EQ(got[1].slot, 1);
  EXPECT_EQ(got[2].kind, Kind::WidgetRect);
  EXPECT_EQ(got[2].rect, (Rect{10, -20, 360, 48}));
  EXPECT_EQ(got[3].kind, Kind::Caps);
  EXPECT_TRUE(has_cap(got[3].text, "widget"));
  EXPECT_FALSE(has_cap(got[3].text, "wid"));
  EXPECT_EQ(got[4].kind, Kind::Command);
  EXPECT_EQ(got[4].text, "settings");
}

TEST(ShellMessages, ReportIsWholeOnlyAtItsEnd) {
  ShellMessages p;
  EXPECT_TRUE(p.feed("report\nid\t42\ncaption\tA window\n").empty());
  EXPECT_TRUE(p.feed("app\tXTerm\ne").empty());
  const auto got = p.feed("nd\ndone 0\n");
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].kind, Kind::Report);
  EXPECT_EQ(got[0].text, "id\t42\ncaption\tA window\napp\tXTerm\n");
  EXPECT_EQ(got[1].kind, Kind::Done);
}

TEST(ShellMessages, ResetDropsAReportCutOff) {
  // Disconnected mid-report: the next connection's messages must not end up in it.
  ShellMessages p;
  EXPECT_TRUE(p.feed("report\nid\t1\ncapt").empty());
  p.reset();
  const auto got = p.feed("caps widget\nreport\nid\t2\nend\n");
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].kind, Kind::Caps);
  EXPECT_EQ(got[1].kind, Kind::Report);
  EXPECT_EQ(got[1].text, "id\t2\n");
}

TEST(ShellMessages, BadLinesAreSkipped) {
  ShellMessages p;
  const auto got = p.feed("done\ndone x\ndone -1\nwidget-rect 1 2 3\nwidget-rect 1 2 3 4 5\ncapsule\ncommand \n"
                          "nonsense\n\r\ncaps\ncommand quit\r\n");
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].kind, Kind::Caps);  // an older extension's empty caps: nothing it can do
  EXPECT_FALSE(has_cap(got[0].text, "widget"));
  EXPECT_EQ(got[1].kind, Kind::Command);
  EXPECT_EQ(got[1].text, "quit");
}

TEST(InstanceCommand, FirstWordIsTheCommand) {
  auto c = parse_instance_command("show-settings displays/widget\n");
  ASSERT_TRUE(c);
  EXPECT_EQ(c->name, "show-settings");
  EXPECT_EQ(c->argument, "displays/widget");
  c = parse_instance_command("show-settings quit");  // a page named like a command is a page
  ASSERT_TRUE(c);
  EXPECT_EQ(c->name, "show-settings");
  EXPECT_EQ(c->argument, "quit");
  c = parse_instance_command("  status \r\n");
  ASSERT_TRUE(c);
  EXPECT_EQ(c->name, "status");
  EXPECT_EQ(c->argument, "");
  EXPECT_FALSE(parse_instance_command(" \n"));
}
