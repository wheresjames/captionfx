// `captionfx --status` JSON.

#include <captionfx/status.hpp>

#include <gtest/gtest.h>

#include <limits>

using namespace captionfx;

TEST(StatusJson, EscapesStrings) {
  EXPECT_EQ(json_escape("plain"), "plain");
  EXPECT_EQ(json_escape("a\"b\\c"), "a\\\"b\\\\c");
  EXPECT_EQ(json_escape("line\nnext\ttab"), "line\\nnext\\ttab");
  EXPECT_EQ(json_escape(std::string("\x01\x1f", 2)), "\\u0001\\u001f");
  EXPECT_EQ(json_escape("Artist – Track 1"), "Artist – Track 1");  // UTF-8 unchanged
}

TEST(StatusJson, WithoutTarget) {
  Status s;
  s.version = "3.0.0";
  s.pid = 42;
  s.config_path = "/tmp/c.toml";
  s.focused_app = "xterm";
  s.effect = "bars";
  s.fps = 29.954f;
  const std::string j = status_json(s);
  EXPECT_NE(j.find("\"version\": \"3.0.0\""), std::string::npos);
  EXPECT_NE(j.find("\"pid\": 42"), std::string::npos);
  EXPECT_NE(j.find("\"target\": null"), std::string::npos);
  EXPECT_NE(j.find("\"focused_app\": \"xterm\""), std::string::npos);
  EXPECT_NE(j.find("\"fps\": 29.95"), std::string::npos);
  EXPECT_NE(j.find("\"visible\": false"), std::string::npos);
  EXPECT_EQ(j.front(), '{');
  EXPECT_EQ(j.back(), '\n');
}

TEST(StatusJson, WithTarget) {
  Status s;
  s.visible = true;
  StatusTarget t;
  t.id = 0x1a00007;
  t.app = "XTerm";
  t.title = "say \"hi\"";
  t.strip = {10, 20, 300, 24};
  t.recreated = true;
  t.title_area = {30, 0, 200, 24};
  t.holes = {{250, 2, 20, 20}, {275, 2, 20, 20}};
  s.target = t;
  s.text = "Artist – Song";
  s.text_is_song = true;
  const std::string j = status_json(s);
  EXPECT_NE(j.find("\"id\": 27262983"), std::string::npos);
  EXPECT_NE(j.find("\"title\": \"say \\\"hi\\\"\""), std::string::npos);
  EXPECT_NE(j.find("\"strip\": {\"x\": 10, \"y\": 20, \"w\": 300, \"h\": 24}"), std::string::npos);
  EXPECT_NE(j.find("\"recreated\": true"), std::string::npos);
  EXPECT_NE(j.find("\"holes\": [{\"x\": 250, \"y\": 2, \"w\": 20, \"h\": 20}, {\"x\": 275"), std::string::npos);
  EXPECT_NE(j.find("\"text_is_song\": true"), std::string::npos);
  EXPECT_NE(j.find("\"visible\": true"), std::string::npos);
}

TEST(StatusJson, NonFiniteNumbersStayValid) {
  Status s;
  s.fps = std::numeric_limits<float>::quiet_NaN();
  EXPECT_NE(status_json(s).find("\"fps\": 0,"), std::string::npos);
}

TEST(StatusJson, Mood) {
  Status s;
  s.analysis = "mood tempo";
  s.mood.energy = 0.75f;
  s.mood.tempo = 128.0f;
  s.mood.sections = 2;
  const std::string j = status_json(s);
  EXPECT_NE(j.find("\"analysis\": \"mood tempo\""), std::string::npos);
  EXPECT_NE(j.find("\"energy\": 0.75"), std::string::npos);
  EXPECT_NE(j.find("\"tempo\": 128.00"), std::string::npos);
  EXPECT_NE(j.find("\"sections\": 2"), std::string::npos);
}

TEST(StatusJson, Displays) {
  Status s;
  EXPECT_NE(status_json(s).find("\"displays\": [],"), std::string::npos);
  StatusDisplay w;
  w.name = "widget";
  w.enabled = true;
  w.visible = true;
  w.rect = {10, 20, 360, 48};
  w.fps = 60;
  w.docked = true;
  w.text = "Song";
  s.displays.push_back(w);
  StatusDisplay t;
  t.name = "tray";
  t.reason = "no system tray";
  s.displays.push_back(t);
  const std::string j = status_json(s);
  EXPECT_NE(j.find("{\"name\": \"widget\", \"enabled\": true, \"visible\": true, "
                   "\"rect\": {\"x\": 10, \"y\": 20, \"w\": 360, \"h\": 48}, \"fps\": 60.00"),
            std::string::npos);
  EXPECT_NE(j.find("\"docked\": true"), std::string::npos);
  EXPECT_NE(j.find("\"reason\": \"no system tray\"}"), std::string::npos);
}
