/*
 * Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
 * SPDX-License-Identifier: GPL-3.0
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "hola/vtterm.h"
#include "test_framework.h"

TEST(collapse_plain_text_unchanged) {
    char *o = vtterm_collapse_cr("hello world\nsecond line\n");
    ASSERT_STREQ(o, "hello world\nsecond line\n");
    free(o);
}

TEST(collapse_cr_progress_keeps_last) {
    char *o = vtterm_collapse_cr("12%\r45%\r100%\n");
    ASSERT_STREQ(o, "100%\n");
    free(o);
}

TEST(collapse_cr_shorter_write_leaves_stale_tail) {
    char *o = vtterm_collapse_cr("abcdef\rXY\n");
    ASSERT_STREQ(o, "XYcdef\n");
    free(o);
}

TEST(collapse_trailing_erase_to_eol_truncates) {
    char *o = vtterm_collapse_cr("12345\r99\x1b[K\n");
    ASSERT_STREQ(o, "99\n");
    free(o);
}

TEST(collapse_preserves_sgr_bytes) {
    char *o = vtterm_collapse_cr("\x1b[32mok\x1b[0m\n");
    ASSERT_STREQ(o, "\x1b[32mok\x1b[0m\n");
    free(o);
}

TEST(screen_plain_lines) {
    vtterm *vt = vtterm_new(20, 5);
    vtterm_feed(vt, "one\r\ntwo\r\n", 10);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "one\ntwo");
    free(o);
    vtterm_free(vt);
}

TEST(screen_clear_and_cursor_home) {
    vtterm *vt = vtterm_new(20, 5);
    vtterm_feed(vt, "garbage everywhere\r\nmore junk", 28);
    vtterm_feed(vt, "\x1b[2J\x1b[H", 7);
    vtterm_feed(vt, "clean", 5);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "clean");
    free(o);
    vtterm_free(vt);
}

TEST(screen_cursor_position_overwrite) {
    vtterm *vt = vtterm_new(20, 5);
    vtterm_feed(vt, "aaaaa\r\nbbbbb\r\nccccc", 19);
    vtterm_feed(vt, "\x1b[2;3HXX", 8);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "aaaaa\nbbXXb\nccccc");
    free(o);
    vtterm_free(vt);
}

TEST(screen_scrolls_when_past_bottom) {
    vtterm *vt = vtterm_new(10, 2);
    vtterm_feed(vt, "l1\nl2\nl3\nl4", 11);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "l3\nl4");
    free(o);
    vtterm_free(vt);
}

TEST(screen_altscreen_detected_and_frames_isolated) {
    vtterm *vt = vtterm_new(20, 4);
    vtterm_feed(vt, "primary text\n", 13);
    vtterm_feed(vt, "\x1b[?1049h", 8);
    vtterm_feed(vt, "PAGER VIEW", 10);
    ASSERT_TRUE(vtterm_saw_altscreen(vt));
    char *alt = vtterm_render(vt, false);
    ASSERT_STREQ(alt, "PAGER VIEW");
    free(alt);

    vtterm_feed(vt, "\x1b[?1049l", 8);
    char *back = vtterm_render(vt, false);
    ASSERT_STREQ(back, "PAGER VIEW");
    free(back);
    vtterm_free(vt);
}

TEST(screen_erase_line_to_eol) {
    vtterm *vt = vtterm_new(20, 3);
    vtterm_feed(vt, "keep THIS AWAY", 14);
    vtterm_feed(vt, "\r\x1b[5C\x1b[K", 8);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "keep");
    free(o);
    vtterm_free(vt);
}

TEST(screen_carriage_return_progress_in_grid) {
    vtterm *vt = vtterm_new(20, 3);
    vtterm_feed(vt, "Downloading  10%\rDownloading  55%\rDownloading 100%", 49);
    char *o = vtterm_render(vt, false);
    ASSERT_STREQ(o, "Downloading 100%");
    free(o);
    vtterm_free(vt);
}

TEST(screen_render_color_roundtrip) {
    vtterm *vt = vtterm_new(20, 2);
    vtterm_feed(vt, "\x1b[31mred\x1b[0m normal", 19);
    char *o = vtterm_render(vt, true);

    ASSERT_TRUE(strstr(o, "\x1b[31m") != NULL);
    ASSERT_TRUE(strstr(o, "red") != NULL);
    ASSERT_TRUE(strstr(o, "normal") != NULL);
    free(o);
    vtterm_free(vt);
}

int main(void) {
    RUN_TEST(collapse_plain_text_unchanged);
    RUN_TEST(collapse_cr_progress_keeps_last);
    RUN_TEST(collapse_cr_shorter_write_leaves_stale_tail);
    RUN_TEST(collapse_trailing_erase_to_eol_truncates);
    RUN_TEST(collapse_preserves_sgr_bytes);
    RUN_TEST(screen_plain_lines);
    RUN_TEST(screen_clear_and_cursor_home);
    RUN_TEST(screen_cursor_position_overwrite);
    RUN_TEST(screen_scrolls_when_past_bottom);
    RUN_TEST(screen_altscreen_detected_and_frames_isolated);
    RUN_TEST(screen_erase_line_to_eol);
    RUN_TEST(screen_carriage_return_progress_in_grid);
    RUN_TEST(screen_render_color_roundtrip);
    return REPORT();
}
