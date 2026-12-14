/*
 * fypal-test.c - libfypalette tests
 *
 * Copyright (c) 2026 Pantelis Antoniou <pantelis.antoniou@konsulko.com>
 *
 * SPDX-License-Identifier: MIT
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define FYPAL_TEST_PTY 1
#endif

#include "libfypalette.h"

static int failures;

#define CHECK(cond)							\
	do {								\
		if (!(cond)) {						\
			fprintf(stderr, "%s:%d: check failed: %s\n",	\
				__FILE__, __LINE__, #cond);		\
			failures++;					\
		}							\
	} while (0)

static int channel_diff(uint32_t a, uint32_t b)
{
	int d, max = 0, s;

	for (s = 0; s <= 16; s += 8) {
		d = abs((int)((a >> s) & 0xff) - (int)((b >> s) & 0xff));
		if (d > max)
			max = d;
	}
	return max;
}

static struct fypal_ctx *ember(const struct fypal_caps *caps)
{
	struct fypal_ctx *ctx;

	ctx = fypal_ctx_create(caps);
	if (fypal_ctx_load_builtin(ctx, "ember")) {
		fprintf(stderr, "ember: %s\n", fypal_ctx_error(ctx));
		failures++;
	}
	return ctx;
}

/* A context loaded from a theme text, reporting a failure. */
static struct fypal_ctx *theme(const char *text)
{
	struct fypal_ctx *ctx;

	ctx = fypal_ctx_create(NULL);
	if (fypal_ctx_load(ctx, text, "test")) {
		fprintf(stderr, "theme: %s\n", fypal_ctx_error(ctx));
		failures++;
	}
	return ctx;
}

/* A theme text that must fail with a message that contains want. */
static void theme_fails(const char *text, const char *want, int line)
{
	struct fypal_ctx *ctx;
	const char *err;

	ctx = fypal_ctx_create(NULL);
	if (!fypal_ctx_load(ctx, text, "test")) {
		fprintf(stderr, "%s:%d: theme loaded: %s\n", __FILE__, line, text);
		failures++;
	} else {
		err = fypal_ctx_error(ctx);
		if (!strstr(err, want)) {
			fprintf(stderr, "%s:%d: error \"%s\" lacks \"%s\"\n",
				__FILE__, line, err, want);
			failures++;
		}
	}
	fypal_ctx_destroy(ctx);
}

static void test_lab_roundtrip(void)
{
	static const uint32_t samples[] = {
		0x000000, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff,
		0x16150f, 0xd9a961, 0x6dbcc8, 0x808080, 0x123456,
	};
	struct fypal_lab lab;
	bool in;
	size_t i;

	for (i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
		lab = fypal_rgb_to_lab(samples[i]);
		CHECK(fypal_lab_to_rgb(lab, &in) == samples[i]);
		CHECK(in);
	}
	lab = fypal_rgb_to_lab(0xffffff);
	CHECK(fabs(lab.L - 1.0) < 1e-4);
	CHECK(fabs(lab.a) < 1e-4 && fabs(lab.b) < 1e-4);
}

static void test_lch_reference(void)
{
	struct fypal_lch c = { .L = 0.76, .C = 0.10, .h = 65.0 };

	/* reference values from an independent OKLCH implementation */
	CHECK(channel_diff(fypal_lch_to_rgb(c), 0xdda46b) <= 1);
	c.h = 250.0;
	CHECK(channel_diff(fypal_lch_to_rgb(c), 0x7fb6ee) <= 1);
	c.h = 25.0;
	CHECK(channel_diff(fypal_lch_to_rgb(c), 0xea9891) <= 1);
}

static void test_gamut_map(void)
{
	struct fypal_lch want = { .L = 0.70, .C = 0.30, .h = 190.0 }, got;
	uint32_t rgb;

	rgb = fypal_lch_to_rgb(want);
	got = fypal_lab_to_lch(fypal_rgb_to_lab(rgb));
	CHECK(fabs(got.L - want.L) < 0.01);
	CHECK(got.C < want.C);
	CHECK(fabs(got.h - want.h) < 3.0);
	want.C = NAN;
	CHECK(fypal_lch_to_rgb(want) <= 0xffffff);
}

static void test_xterm256(void)
{
	CHECK(fypal_rgb_to_xterm256(0x000000) == 16);
	CHECK(fypal_rgb_to_xterm256(0xffffff) == 231);
	CHECK(fypal_rgb_to_xterm256(0xff0000) == 196);
	CHECK(fypal_rgb_to_xterm256(0x808080) == 244);
	CHECK(fypal_rgb_to_xterm256(0x5f87af) == 67);
	CHECK(fypal_xterm_to_rgb(67) == 0x5f87af);
	CHECK(fypal_xterm_to_rgb(232) == 0x080808);
	CHECK(fypal_xterm_to_rgb(256) == FYPAL_RGB_INVALID);
}

/* The distance of two hue angles in degrees, 0 to 180. */
static double hue_distance(double a, double b)
{
	double d;

	d = fmod(fabs(a - b), 360.0);
	return d > 180.0 ? 360.0 - d : d;
}

/*
 * A coloured source keeps its hue at 256 colours: a dark diff wash does not
 * become a grey or an olive of the cube.
 */
/* An xterm entry quantises to an entry of the same colour, on every call. */
static void test_xterm256_entries(void)
{
	int i, pass, j;

	for (pass = 0; pass < 2; pass++) {
		for (i = 16; i < 256; i++) {
			j = fypal_rgb_to_xterm256(fypal_xterm_to_rgb(i));
			CHECK(fypal_xterm_to_rgb(j) == fypal_xterm_to_rgb(i));
		}
	}
}

static void test_xterm256_hue(void)
{
	static const uint32_t rgb[] = {
		0x476f48,	/* the add wash over aubergine */
		0x6c3834,	/* the delete wash over black */
		0x2d542f,	/* the add wash over black */
		0x89524d,	/* the delete wash over aubergine */
	};
	struct fypal_lch src, got;
	size_t i;

	for (i = 0; i < sizeof(rgb) / sizeof(rgb[0]); i++) {
		src = fypal_lab_to_lch(fypal_rgb_to_lab(rgb[i]));
		got = fypal_lab_to_lch(fypal_rgb_to_lab(
			fypal_xterm_to_rgb(fypal_rgb_to_xterm256(rgb[i]))));
		if (got.C < 0.3 * src.C || hue_distance(got.h, src.h) > 20) {
			fprintf(stderr, "#%06x at 256 colours: C %.3f h %.1f, "
				"source C %.3f h %.1f\n", rgb[i], got.C, got.h,
				src.C, src.h);
			failures++;
		}
	}
	/* a neutral colour still takes the nearest grey */
	CHECK(fypal_rgb_to_xterm256(0x808080) == 244);
}

static void test_ansi16(void)
{
	CHECK(fypal_rgb_to_ansi16(0xff0000) == 9);
	CHECK(fypal_rgb_to_ansi16(0x000000) == 0);
	CHECK(fypal_rgb_to_ansi16(0xffffff) == 15);
	CHECK(fypal_rgb_to_ansi16(0x00cdcd) == 6);
}

static void test_contrast(void)
{
	CHECK(fabs(fypal_contrast(0x000000, 0xffffff) - 21.0) < 0.01);
	CHECK(fabs(fypal_contrast(0x777777, 0x777777) - 1.0) < 0.01);
}

static void test_sgr_rgb(void)
{
	char buf[64];
	int n;

	fypal_sgr_params_rgb(0x0a0b0c, FYPAL_LAYER_BG, FYPAL_DEPTH_TRUECOLOR,
			     buf, sizeof(buf));
	CHECK(!strcmp(buf, "48;2;10;11;12"));
	fypal_sgr_params_rgb(0xff0000, FYPAL_LAYER_FG, FYPAL_DEPTH_256,
			     buf, sizeof(buf));
	CHECK(!strcmp(buf, "38;5;196"));
	fypal_sgr_params_rgb(0xff0000, FYPAL_LAYER_UL, FYPAL_DEPTH_256,
			     buf, sizeof(buf));
	CHECK(!strcmp(buf, "58;5;196"));
	fypal_sgr_params_rgb(0xff0000, FYPAL_LAYER_FG, FYPAL_DEPTH_16,
			     buf, sizeof(buf));
	CHECK(!strcmp(buf, "91"));
	n = fypal_sgr_params_rgb(0xff0000, FYPAL_LAYER_UL, FYPAL_DEPTH_16,
				 buf, sizeof(buf));
	CHECK(n == 0 && !buf[0]);
	n = fypal_sgr_params_rgb(0xff0000, FYPAL_LAYER_FG, FYPAL_DEPTH_NONE,
				 buf, sizeof(buf));
	CHECK(n == 0 && !buf[0]);
	fypal_sgr_params_ansi16(FYPAL_ANSI_DEFAULT, FYPAL_LAYER_BG, buf,
				sizeof(buf));
	CHECK(!strcmp(buf, "49"));
	fypal_sgr_params_ansi16(3, FYPAL_LAYER_BG, buf, sizeof(buf));
	CHECK(!strcmp(buf, "43"));
	n = fypal_sgr_params_ansi16(FYPAL_ANSI_NONE, FYPAL_LAYER_FG, buf,
				    sizeof(buf));
	CHECK(n == 0);
}

static void test_color_parse(void)
{
	CHECK(fypal_color_parse("#f0a") == 0xff00aa);
	CHECK(fypal_color_parse(" #16150F ") == 0x16150f);
	CHECK(fypal_color_parse("196") == 0xff0000);
	CHECK(fypal_color_parse("brightred") == 0xff0000);
	CHECK(fypal_color_parse("green") == 0x00cd00);
	CHECK(channel_diff(fypal_color_parse("oklch(0.76 0.10 65)"), 0xdda46b) <= 1);
	CHECK(channel_diff(fypal_color_parse("oklch(76% 0.10 65)"), 0xdda46b) <= 1);
	CHECK(fypal_color_parse("oklch(0.76 0.10)") == FYPAL_RGB_INVALID);
	CHECK(fypal_color_parse("#12345") == FYPAL_RGB_INVALID);
	CHECK(fypal_color_parse("256") == FYPAL_RGB_INVALID);
	CHECK(fypal_color_parse("ink") == FYPAL_RGB_INVALID);
	CHECK(fypal_color_parse("") == FYPAL_RGB_INVALID);
}

static void test_theme_builtin(void)
{
	struct fypal_ctx *ctx;
	bool found = false;
	const char *name;
	size_t i;

	for (i = 0; (name = fypal_builtin_theme_name(i)); i++)
		found |= !strcmp(name, "ember");
	CHECK(found);
	CHECK(fypal_builtin_theme_text("ember") != NULL);
	CHECK(fypal_builtin_theme_text("nope") == NULL);

	ctx = ember(NULL);
	CHECK(!*fypal_ctx_error(ctx));
	CHECK(fypal_ctx_color_count(ctx) >= 22);
	CHECK(fypal_ctx_role_count(ctx) > 50);
	CHECK(fypal_ctx_load_builtin(ctx, "nope") == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "nope") != NULL);
	fypal_ctx_destroy(ctx);
}

/* A built-in theme gives the same colours and roles as a parse of its text. */
static void test_theme_builtin_text(void)
{
	struct fypal_ctx *a, *b;
	enum fypal_variant v;
	const char *name, *ca, *cb;
	size_t i, j;

	for (i = 0; (name = fypal_builtin_theme_name(i)); i++) {
		for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
			a = fypal_ctx_create(NULL);
			b = fypal_ctx_create(NULL);
			CHECK(a && b);
			fypal_ctx_set_variant(a, v);
			fypal_ctx_set_variant(b, v);
			CHECK(!fypal_ctx_load_builtin(a, name));
			CHECK(!fypal_ctx_load(b, fypal_builtin_theme_text(name), name));
			CHECK(fypal_ctx_color_count(a) == fypal_ctx_color_count(b));
			CHECK(fypal_ctx_role_count(a) == fypal_ctx_role_count(b));
			for (j = 0; j < fypal_ctx_color_count(a); j++) {
				ca = fypal_ctx_color_name(a, j);
				CHECK(fypal_ctx_color(a, ca) == fypal_ctx_color(b, ca));
			}
			for (j = 0; j < fypal_ctx_role_count(a); j++) {
				ca = fypal_role_on(a, fypal_ctx_role_at(a, j));
				cb = fypal_role_on(b, fypal_ctx_role_at(b, j));
				CHECK(!strcmp(ca, cb));
			}
			fypal_ctx_destroy(a);
			fypal_ctx_destroy(b);
		}
	}
}

/* A switch of the variant gives what a fresh context gives, and a change of a
 * definition is seen after the switch. */
static void test_variant_switch(void)
{
	struct fypal_ctx *a, *b;
	enum fypal_variant v;
	const char *name;
	size_t i;
	int pass;

	a = ember(NULL);
	b = ember(NULL);
	for (pass = 0; pass < 3; pass++) {
		for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
			fypal_ctx_set_variant(a, v);
			fypal_ctx_set_variant(b, v);
			/* b is evaluated again, a uses what it kept */
			CHECK(!fypal_ctx_check(b));
			for (i = 0; i < fypal_ctx_color_count(a); i++) {
				name = fypal_ctx_color_name(a, i);
				CHECK(fypal_ctx_color(a, name) == fypal_ctx_color(b, name));
			}
		}
	}
	/* a changed definition replaces the kept evaluation of both variants */
	CHECK(!fypal_ctx_define_color(a, "zz_test", FYPAL_SECTION_ALL, "#102030"));
	for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
		fypal_ctx_set_variant(a, v);
		CHECK(fypal_ctx_color(a, "zz_test") == 0x102030);
	}
	fypal_ctx_destroy(a);
	fypal_ctx_destroy(b);
}

static void test_theme_expr(void)
{
	struct fypal_ctx *ctx;
	double v;

	ctx = theme("params: {a: 2, b: 'a * 3 + (1 - 0.5)', neg: '-a', "
		    "div: 'b / 4'}\n"
		    "colors: {c1: '#102030', c2: 'oklch(0.5, 0, 0)', "
		    "c3: 'mix(#000000 #ffffff 0.5)', c4: 'rgb(1, 2, 300)', "
		    "c5: 'xterm(196)', c6: c1, c7: 'oklch(a / 4 0 0)'}\n");
	CHECK(!fypal_ctx_param(ctx, "b", &v) && fabs(v - 6.5) < 1e-9);
	CHECK(!fypal_ctx_param(ctx, "neg", &v) && v == -2.0);
	CHECK(!fypal_ctx_param(ctx, "div", &v) && fabs(v - 1.625) < 1e-9);
	CHECK(fypal_ctx_param(ctx, "nope", &v) == -1);
	CHECK(fypal_ctx_color(ctx, "c1") == 0x102030);
	CHECK(fypal_ctx_color(ctx, "c4") == 0x0102ff);
	CHECK(fypal_ctx_color(ctx, "c5") == 0xff0000);
	CHECK(fypal_ctx_color(ctx, "c6") == 0x102030);
	CHECK(channel_diff(fypal_ctx_color(ctx, "c3"), 0x636363) <= 2);
	CHECK(channel_diff(fypal_ctx_color(ctx, "c2"), 0x636363) <= 2);
	CHECK(channel_diff(fypal_ctx_color(ctx, "c7"), 0x636363) <= 2);
	CHECK(fypal_ctx_color(ctx, "nope") == FYPAL_RGB_INVALID);
	fypal_ctx_destroy(ctx);
}

static void test_theme_sections(void)
{
	struct fypal_ctx *ctx;
	double v;

	ctx = theme("params: {a: 1, b: 'a + 10'}\n"
		    "dark: {params: {a: 2}, colors: {c: '#000000'}}\n"
		    "light: {params: {a: 3}}\n"
		    "colors: {c: '#ffffff'}\n");
	CHECK(fypal_ctx_variant(ctx) == FYPAL_VARIANT_DARK);
	CHECK(!fypal_ctx_param(ctx, "b", &v) && v == 12.0);
	CHECK(fypal_ctx_color(ctx, "c") == 0x000000);
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(!fypal_ctx_param(ctx, "b", &v) && v == 13.0);
	CHECK(fypal_ctx_color(ctx, "c") == 0xffffff);
	fypal_ctx_destroy(ctx);
}

static void test_theme_errors(void)
{
	theme_fails("colors: {x: 'oklch(nope, 0, 0)'}", "undefined parameter 'nope'",
		    __LINE__);
	theme_fails("params: {a: b, b: a}\ncolors: {x: 'oklch(a 0 0)'}",
		    "depends on itself", __LINE__);
	theme_fails("colors: {x: 'oklch(0.5, 0.1, 30'}", "expected ')'", __LINE__);
	theme_fails("colors: {x: 'oklch(0.5 0.1'}", "expected a number", __LINE__);
	theme_fails("params: {a: '1 2'}", "unexpected", __LINE__);
	theme_fails("params: {a: '1 / 0'}", "division by zero", __LINE__);
	theme_fails("colors: {x: 'hsl(1 2 3)'}", "unknown function", __LINE__);
	theme_fails("colors: {x: '#12'}", "invalid colour", __LINE__);
	theme_fails("colors: {x: 'y'}", "undefined colour 'y'", __LINE__);
	theme_fails("colors: [", "test", __LINE__);
	theme_fails("colours: {}", "unknown key 'colours'", __LINE__);
	theme_fails("roles: {r: {fg: nocolor}}", "nocolor", __LINE__);
	theme_fails("roles: {r: {fg: '#000', sparkle: 1}}",
		    "roles/r.sparkle: must be a mapping or a string", __LINE__);
	theme_fails("roles: {r: {fg: '#000', sparkle: yes}}",
		    "unknown field 'yes'", __LINE__);
	theme_fails("roles: {r: {fg: [a]}}", "invalid value of 'fg'", __LINE__);
	theme_fails("roles: {r: 'bold sparkly'}", "sparkly", __LINE__);
	theme_fails("colors: {x: '#000'}\nansi16: {x: 20}", "0-15", __LINE__);
	theme_fails("dark: {colors: {x: '#000'}}", "light variant", __LINE__);
	theme_fails("terminal16: {16: '#000'}", "slot", __LINE__);
	theme_fails("fypalette: 2", "version", __LINE__);
	theme_fails("dark: {roles: {}}", "unknown key 'roles'", __LINE__);
	theme_fails("params: {'bad-name': 1}", "invalid parameter", __LINE__);
}

static void test_theme_api(void)
{
	struct fypal_ctx *ctx;
	uint32_t pal[16];

	ctx = fypal_ctx_create(NULL);
	CHECK(!fypal_ctx_set_param(ctx, "l", FYPAL_SECTION_ALL, 0.5));
	CHECK(!fypal_ctx_define_param(ctx, "l2", FYPAL_SECTION_LIGHT, "l + 0.1"));
	CHECK(!fypal_ctx_define_color(ctx, "g", FYPAL_SECTION_ALL,
				      "oklch(l, 0, 0)"));
	CHECK(!fypal_ctx_define_color(ctx, "g", FYPAL_SECTION_LIGHT,
				      "oklch(l2, 0, 0)"));
	CHECK(!fypal_ctx_define_role(ctx, "r", "fg=g bold"));
	CHECK(!fypal_ctx_check(ctx));
	CHECK(channel_diff(fypal_ctx_color(ctx, "g"), 0x636363) <= 2);
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(fypal_ctx_color(ctx, "g") > 0x636363);
	CHECK(!fypal_ctx_define_terminal16(ctx, 3, FYPAL_SECTION_ALL, "g"));
	CHECK(!fypal_ctx_terminal16(ctx, pal));
	CHECK(pal[3] == fypal_ctx_color(ctx, "g"));
	CHECK(pal[4] == FYPAL_RGB_INVALID);
	CHECK(fypal_ctx_set_param(ctx, "x", FYPAL_SECTION_ALL, NAN) == -1);
	CHECK(fypal_ctx_define_color(ctx, "default", FYPAL_SECTION_ALL, "#000") == -1);
	CHECK(fypal_ctx_define_terminal16(ctx, 16, FYPAL_SECTION_ALL, "g") == -1);
	CHECK(fypal_ctx_set_ansi16(ctx, "g", FYPAL_SECTION_ALL, 16) == -1);

	/* a role that names an undefined colour fails the check */
	CHECK(!fypal_ctx_define_role(ctx, "s", "fg=later"));
	CHECK(fypal_ctx_check(ctx) == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "later") != NULL);
	CHECK(!fypal_ctx_define_color(ctx, "later", FYPAL_SECTION_ALL, "#010203"));
	CHECK(!fypal_ctx_check(ctx));
	fypal_ctx_destroy(ctx);
}

static void test_param_strings(void)
{
	struct fypal_ctx *ctx = fypal_ctx_create(NULL);
	double value;
	const char *text;

	CHECK(!fypal_ctx_load(ctx,
		"params: {md.code.rules: none, n: 2, label: {string: 'hello world'}, alias: n}\n"
		"dark: {params: {md.code.rules: bubble-rule-faint}}\n"
		"light: {params: {md.code.rules: top}}\n", "strings"));
	text = fypal_ctx_param_string(ctx, "md.code.rules");
	CHECK(text && !strcmp(text, "bubble-rule-faint"));
	CHECK(fypal_ctx_param(ctx, "md.code.rules", &value) == -1);
	CHECK(fypal_ctx_param_string(ctx, "n") == NULL);
	CHECK(fypal_ctx_param_string(ctx, "missing") == NULL);
	text = fypal_ctx_param_string(ctx, "label");
	CHECK(text && !strcmp(text, "hello world"));
	CHECK(!fypal_ctx_param(ctx, "alias", &value) && value == 2);
	CHECK(!fypal_ctx_set_param(ctx, "alias", FYPAL_SECTION_ALL, 2));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	text = fypal_ctx_param_string(ctx, "md.code.rules");
	CHECK(text && !strcmp(text, "top"));
	CHECK(!fypal_ctx_set_param_string(ctx, "n", FYPAL_SECTION_LIGHT, "both"));
	CHECK(!fypal_ctx_check(ctx));
	CHECK(fypal_ctx_param(ctx, "n", &value) == -1);
	CHECK(!fypal_ctx_set_param(ctx, "n", FYPAL_SECTION_LIGHT, 3));
	CHECK(!fypal_ctx_param(ctx, "n", &value) && value == 3);
	CHECK(fypal_ctx_param_string(ctx, "n") == NULL);
	CHECK(!fypal_ctx_define_param(ctx, "bad", FYPAL_SECTION_ALL, "md.code.rules"));
	CHECK(fypal_ctx_check(ctx) == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "is a string") != NULL);
	fypal_ctx_destroy(ctx);
}

static void test_theme_ground(void)
{
	struct fypal_ctx *ctx;
	struct fypal_lch lch;
	double v;

	ctx = theme("ground: {l: gl, c: gc, h: gh}\n"
		    "params: {gc: 0, gh: 0}\n"
		    "dark: {params: {gl: 0.2}}\n"
		    "light: {params: {gl: 0.9}}\n"
		    "colors: {g: 'oklch(gl, gc, gh)', "
		    "r: 'oklch(gl + 0.05, gc, gh)'}\n");
	/* the colour of the terminal becomes the ground of the active variant */
	CHECK(!fypal_ctx_set_ground(ctx, 0x1e1e2e));
	CHECK(channel_diff(fypal_ctx_color(ctx, "g"), 0x1e1e2e) <= 1);
	lch = fypal_lab_to_lch(fypal_rgb_to_lab(0x1e1e2e));
	CHECK(!fypal_ctx_param(ctx, "gl", &v) && fabs(v - lch.L) < 1e-9);
	CHECK(!fypal_ctx_param(ctx, "gc", &v) && fabs(v - lch.C) < 1e-9);
	CHECK(fabs(fypal_rgb_to_lab(fypal_ctx_color(ctx, "r")).L -
		   (lch.L + 0.05)) < 0.01);
	/* the other variant keeps the ground of the theme */
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(!fypal_ctx_param(ctx, "gl", &v) && v == 0.9);
	CHECK(!fypal_ctx_param(ctx, "gc", &v) && v == 0.0);
	fypal_ctx_destroy(ctx);

	/* a theme that names no ground cannot take one */
	ctx = theme("params: {a: 1}\n");
	CHECK(fypal_ctx_set_ground(ctx, 0x000000) == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "names no ground") != NULL);
	CHECK(fypal_ctx_define_ground(ctx, "a", "b", NULL) == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "ground") != NULL);
	CHECK(!fypal_ctx_define_ground(ctx, "a", "b", "c"));
	CHECK(!fypal_ctx_set_ground(ctx, 0x000000));
	CHECK(!fypal_ctx_param(ctx, "a", &v) && fabs(v) < 1e-9);
	fypal_ctx_destroy(ctx);

	theme_fails("ground: {l: gl, c: gc}", "ground: must name l, c and h",
		    __LINE__);
	theme_fails("ground: {l: gl, c: gc, h: gh, x: gx}",
		    "ground: must name l, c and h", __LINE__);
	theme_fails("dark: {ground: {l: a, c: b, h: c}}", "unknown key 'ground'",
		    __LINE__);
}

static void test_theme_ansi16(void)
{
	struct fypal_caps caps = {
		.depth = FYPAL_DEPTH_16,
		.attrs = FYPAL_ATTR_ALL,
	};
	struct fypal_ctx *ctx;
	char buf[32];

	ctx = ember(&caps);
	fypal_ctx_color_sgr(ctx, "gold", FYPAL_LAYER_FG, buf, sizeof(buf));
	CHECK(!strcmp(buf, "\033[93m"));
	fypal_ctx_color_sgr(ctx, "raise", FYPAL_LAYER_BG, buf, sizeof(buf));
	CHECK(!strcmp(buf, ""));
	fypal_ctx_color_sgr(ctx, "ground", FYPAL_LAYER_BG, buf, sizeof(buf));
	CHECK(!strcmp(buf, "\033[49m"));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	fypal_ctx_color_sgr(ctx, "gold", FYPAL_LAYER_FG, buf, sizeof(buf));
	CHECK(!strcmp(buf, "\033[33m"));
	fypal_ctx_destroy(ctx);

	/* a colour with no ansi16 form takes its nearest ANSI colour */
	ctx = fypal_ctx_create(&caps);
	CHECK(!fypal_ctx_load(ctx, "colors: {red: '#ff0000'}", "test"));
	fypal_ctx_color_sgr(ctx, "red", FYPAL_LAYER_FG, buf, sizeof(buf));
	CHECK(!strcmp(buf, "\033[91m"));
	fypal_ctx_destroy(ctx);
}

static void test_theme_terminal16(void)
{
	struct fypal_ctx *ctx;
	uint32_t pal[16];
	int i;

	ctx = ember(NULL);
	CHECK(fypal_ctx_terminal16(ctx, pal));
	CHECK(pal[15] == fypal_ctx_color(ctx, "ink"));
	/* a bright hue sits further from the ground than its normal form */
	for (i = 1; i <= 6; i++)
		CHECK(fypal_rgb_to_lab(pal[i + 8]).L > fypal_rgb_to_lab(pal[i]).L);
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(fypal_ctx_terminal16(ctx, pal));
	CHECK(pal[0] == fypal_ctx_color(ctx, "ink"));
	fypal_ctx_destroy(ctx);
}

static void test_theme_file(void)
{
	struct fypal_ctx *ctx;
	const char *dir = getenv("FYPAL_THEME_DIR");
	char path[1024];

	if (!dir)
		return;
	snprintf(path, sizeof(path), "%s/ember.yaml", dir);
	ctx = fypal_ctx_create(NULL);
	CHECK(!fypal_ctx_load_file(ctx, path));
	CHECK(fypal_ctx_color(ctx, "ink") != FYPAL_RGB_INVALID);
	CHECK(fypal_ctx_load_file(ctx, "/nonexistent/theme.yaml") == -1);
	CHECK(*fypal_ctx_error(ctx));
	fypal_ctx_destroy(ctx);
}

static void test_ember_gamut(void)
{
	struct fypal_ctx *ctx;
	const char *name;
	size_t i;
	int v;

	ctx = ember(NULL);
	for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
		fypal_ctx_set_variant(ctx, (enum fypal_variant)v);
		for (i = 0; (name = fypal_ctx_color_name(ctx, i)); i++)
			CHECK(fypal_ctx_color(ctx, name) <= 0xffffff);
	}
	fypal_ctx_destroy(ctx);
}

static void test_ember_ramp(void)
{
	static const char *const ramp[] = {
		"ground", "raise", "rule", "faint", "dim", "ink",
	};
	struct fypal_ctx *ctx;
	double prev, L;
	size_t i;

	ctx = ember(NULL);
	prev = -1.0;
	for (i = 0; i < 6; i++) {
		L = fypal_rgb_to_lab(fypal_ctx_color(ctx, ramp[i])).L;
		CHECK(L > prev);
		prev = L;
	}
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	prev = 2.0;
	for (i = 0; i < 6; i++) {
		L = fypal_rgb_to_lab(fypal_ctx_color(ctx, ramp[i])).L;
		CHECK(L < prev);
		prev = L;
	}
	fypal_ctx_destroy(ctx);
}

static void test_ember_contrast(void)
{
	static const char *const text[] = {
		"dim", "ink", "gold", "blue", "violet", "cyan", "green",
		"coral", "green_strong", "coral_strong",
	};
	struct fypal_ctx *ctx;
	uint32_t ground, c;
	size_t i;
	int v;

	/* every colour that carries text reads on the ground at 4.5:1 */
	ctx = ember(NULL);
	for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
		fypal_ctx_set_variant(ctx, (enum fypal_variant)v);
		ground = fypal_ctx_color(ctx, "ground");
		for (i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
			c = fypal_ctx_color(ctx, text[i]);
			if (fypal_contrast(c, ground) < 4.5) {
				fprintf(stderr, "%s on ground: %.2f (variant %d)\n",
					text[i], fypal_contrast(c, ground), v);
				failures++;
			}
		}
	}
	fypal_ctx_destroy(ctx);
}

static void test_ember_surface_contrast(void)
{
	struct fypal_caps caps = { .depth = FYPAL_DEPTH_256,
				   .attrs = FYPAL_ATTR_ALL };
	static const char *const names[] = {
		"card", "wash_add", "wash_del",
	};
	struct fypal_ctx *ctx;
	uint32_t ground, color;
	char buf[64];
	size_t i;
	int v, index;

	ctx = ember(&caps);
	for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
		fypal_ctx_set_variant(ctx, (enum fypal_variant)v);
		fypal_ctx_set_surface_contrast(ctx, 1.5);
		ground = fypal_ctx_color(ctx, "ground");
		ground = fypal_xterm_to_rgb(fypal_rgb_to_xterm256(ground));
		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			color = fypal_ctx_color(ctx, names[i]);
			index = fypal_rgb_to_xterm256(color);
			CHECK(fypal_contrast(ground,
					fypal_xterm_to_rgb(index)) >= 1.49);
		}
	}
	fypal_ctx_set_surface_contrast(ctx, 0);
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_DARK);
	CHECK(fypal_ctx_color(ctx, "card") != FYPAL_RGB_INVALID);
	caps.depth = FYPAL_DEPTH_16;
	fypal_ctx_set_caps(ctx, &caps);
	fypal_ctx_set_surface_contrast(ctx, 1.5);
	fypal_ctx_color_sgr(ctx, "wash_add", FYPAL_LAYER_BG,
			    buf, sizeof(buf));
	CHECK(!strcmp(buf, "\033[42m"));
	fypal_ctx_destroy(ctx);
}

static void test_all_surface_contrast(void)
{
	struct fypal_caps caps = { .depth = FYPAL_DEPTH_TRUECOLOR,
				   .attrs = FYPAL_ATTR_ALL };
	struct fypal_ctx *ctx;
	uint32_t ground, code, text, card;

	ctx = ember(&caps);
	fypal_ctx_set_surface_contrast(ctx, 1.5);
	ground = fypal_ctx_color(ctx, "ground");
	code = fypal_ctx_color(ctx, "raise");
	text = fypal_ctx_color(ctx, "ink");
	card = fypal_ctx_color(ctx, "card");
	CHECK(fypal_contrast(ground, code) < 1.5);
	CHECK(fypal_contrast(ground, card) >= 1.49);
	fypal_ctx_set_surface_scope(ctx, FYPAL_SURFACE_ALL);
	code = fypal_ctx_color(ctx, "raise");
	CHECK(fypal_contrast(ground, code) >= 1.49);
	CHECK(fypal_ctx_color(ctx, "ink") == text);
	fypal_ctx_set_surface_scope(ctx, FYPAL_SURFACE_SELECTED);
	CHECK(fypal_contrast(ground, fypal_ctx_color(ctx, "raise")) < 1.5);
	fypal_ctx_destroy(ctx);
}

static void test_ember_focus(void)
{
	static const char *const text[] = {
		"dim", "ink", "gold", "blue", "violet", "cyan", "green",
		"coral", "green_strong", "coral_strong",
	};
	const struct fypal_style *style;
	const struct fypal_role *role;
	struct fypal_ctx *ctx;
	uint32_t wash, ground, c;
	size_t i;
	int v;

	/*
	 * The ground of what holds the keys is a wash, and text reads on it.
	 * The wash must be seen on any ground, so the minimum contrast is 4.3
	 * and not the 4.5 of body text.
	 */
	ctx = ember(NULL);
	for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
		fypal_ctx_set_variant(ctx, (enum fypal_variant)v);
		wash = fypal_ctx_color(ctx, "wash_focus");
		ground = fypal_ctx_color(ctx, "ground");
		CHECK(wash != FYPAL_RGB_INVALID);
		CHECK(wash != ground);
		for (i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
			c = fypal_ctx_color(ctx, text[i]);
			if (fypal_contrast(c, wash) < 4.3) {
				fprintf(stderr, "%s on wash_focus: %.2f (variant %d)\n",
					text[i], fypal_contrast(c, wash), v);
				failures++;
			}
		}
	}
	/* the work pane names it for a renderer */
	role = fypal_ctx_role(ctx, "pane.focus");
	CHECK(role != NULL);
	style = role ? fypal_role_style(role) : NULL;
	CHECK(style && style->bg == fypal_ctx_color_ref(ctx, "wash_focus"));
	/* and marks its edge, which is seen on any ground */
	role = fypal_ctx_role(ctx, "pane.edge");
	CHECK(role != NULL);
	style = role ? fypal_role_style(role) : NULL;
	CHECK(style && style->fg == fypal_ctx_color_ref(ctx, "blue"));
	CHECK(fypal_ctx_glyph(ctx, "pane.edge", false) != NULL);
	CHECK(fypal_ctx_glyph(ctx, "pane.edge", true) != NULL);
	/* the item of a list that is about to be taken: a ground and a bar */
	role = fypal_ctx_role(ctx, "select.row");
	CHECK(role != NULL);
	style = role ? fypal_role_style(role) : NULL;
	CHECK(style && style->bg == fypal_ctx_color_ref(ctx, "wash_focus"));
	role = fypal_ctx_role(ctx, "select.bar");
	CHECK(role != NULL);
	style = role ? fypal_role_style(role) : NULL;
	CHECK(style && style->fg == fypal_ctx_color_ref(ctx, "blue"));
	CHECK(fypal_ctx_glyph(ctx, "select.bar", false) != NULL);
	CHECK(fypal_ctx_glyph(ctx, "select.bar", true) != NULL);
	fypal_ctx_destroy(ctx);
}

/* Ember over the ground of a terminal: dark and light grounds of real
 * terminal themes. */
static void ember_ground_check(struct fypal_ctx *ctx, enum fypal_variant variant,
			       uint32_t rgb, double raise_step)
{
	static const char *const ramp[] = {
		"ground", "raise", "rule", "faint", "dim", "ink",
	};
	static const char *const text[] = { "dim", "ink" };
	uint32_t ground;
	double prev, L;
	size_t i;

	fypal_ctx_set_variant(ctx, variant);
	CHECK(!fypal_ctx_set_ground(ctx, rgb));
	ground = fypal_ctx_color(ctx, "ground");
	CHECK(channel_diff(ground, rgb) <= 1);
	/* the ramp keeps its steps over the new ground */
	CHECK(fabs(fypal_rgb_to_lab(fypal_ctx_color(ctx, "raise")).L -
		   fypal_rgb_to_lab(ground).L - raise_step) < 0.01);
	prev = variant == FYPAL_VARIANT_DARK ? -1.0 : 2.0;
	for (i = 0; i < sizeof(ramp) / sizeof(ramp[0]); i++) {
		L = fypal_rgb_to_lab(fypal_ctx_color(ctx, ramp[i])).L;
		CHECK(variant == FYPAL_VARIANT_DARK ? L >= prev : L <= prev);
		prev = L;
	}
	for (i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
		if (fypal_contrast(fypal_ctx_color(ctx, text[i]), ground) < 4.5) {
			fprintf(stderr, "%s on ground #%06x: %.2f\n", text[i],
				rgb, fypal_contrast(fypal_ctx_color(ctx, text[i]),
						    ground));
			failures++;
		}
	}
}

static void test_ember_ground(void)
{
	/* not black: 8 bit steps near black are coarser than a ramp step */
	static const uint32_t dark[] = { 0x0d1117, 0x1e1e2e, 0x282c34, 0x002b36 };
	static const uint32_t light[] = { 0xffffff, 0xfdf6e3, 0xeff1f5 };
	struct fypal_ctx *ctx;
	struct fypal_lch lch;
	size_t i;

	/* without a terminal ground, Ember keeps the ramp it always had */
	ctx = ember(NULL);
	lch.L = 0.16;
	lch.C = 0.008;
	lch.h = 85;
	CHECK(fypal_ctx_color(ctx, "ground") == fypal_lch_to_rgb(lch));
	lch.L = 0.20;
	CHECK(fypal_ctx_color(ctx, "raise") == fypal_lch_to_rgb(lch));
	lch.L = 0.92;
	CHECK(fypal_ctx_color(ctx, "ink") == fypal_lch_to_rgb(lch));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	lch.L = 0.95;
	CHECK(fypal_ctx_color(ctx, "raise") == fypal_lch_to_rgb(lch));
	lch.L = 0.21;
	CHECK(fypal_ctx_color(ctx, "ink") == fypal_lch_to_rgb(lch));

	for (i = 0; i < sizeof(dark) / sizeof(dark[0]); i++)
		ember_ground_check(ctx, FYPAL_VARIANT_DARK, dark[i], 0.04);
	for (i = 0; i < sizeof(light) / sizeof(light[0]); i++)
		ember_ground_check(ctx, FYPAL_VARIANT_LIGHT, light[i], -0.03);
	fypal_ctx_destroy(ctx);
}


/*
 * A wash keeps its hue over any ground: a tinted ground, such as the
 * aubergine of a GNOME terminal, does not turn an added row grey.
 */
static void test_ember_wash_hue(void)
{
	static const uint32_t dark[] = {
		0x000000, 0x300a24, 0x0d1117, 0x1e1e2e, 0x002b36,
	};
	static const uint32_t light[] = { 0xffffff, 0xfdf6e3, 0xeff1f5 };
	static const struct {
		const char *name;
		double hue;
		double chroma;
	} washes[] = {
		{ "wash_add", 145, 0.03 },
		{ "wash_del", 25, 0.03 },
		/* a light variant washes focus with little blue */
		{ "wash_focus", 250, 0.01 },
	};
	struct fypal_caps caps = { .depth = FYPAL_DEPTH_TRUECOLOR,
				   .attrs = FYPAL_ATTR_ALL };
	struct fypal_ctx *ctx;
	struct fypal_lch lch;
	uint32_t rgb, wash;
	size_t i, j;
	int v, n, pass;

	ctx = ember(&caps);
	for (pass = 0; pass < 2; pass++) {
		/* fyai asks for surface contrast; the hue must survive it */
		fypal_ctx_set_surface_contrast(ctx, pass ? 1.5 : 0);
		for (v = FYPAL_VARIANT_DARK; v <= FYPAL_VARIANT_LIGHT; v++) {
			fypal_ctx_set_variant(ctx, (enum fypal_variant)v);
			n = v == FYPAL_VARIANT_DARK ?
				(int)(sizeof(dark) / sizeof(dark[0])) :
				(int)(sizeof(light) / sizeof(light[0]));
			for (i = 0; i < (size_t)n; i++) {
				rgb = v == FYPAL_VARIANT_DARK ? dark[i] : light[i];
				CHECK(!fypal_ctx_set_ground(ctx, rgb));
				for (j = 0; j < sizeof(washes) / sizeof(washes[0]); j++) {
					wash = fypal_ctx_color(ctx, washes[j].name);
					lch = fypal_lab_to_lch(fypal_rgb_to_lab(wash));
					if (lch.C < washes[j].chroma ||
					    hue_distance(lch.h, washes[j].hue) > 12) {
						fprintf(stderr, "%s over #%06x: "
							"C %.3f h %.1f\n",
							washes[j].name, rgb,
							lch.C, lch.h);
						failures++;
					}
				}
			}
		}
	}
	fypal_ctx_destroy(ctx);
}

static void test_role_lookup(void)
{
	struct fypal_ctx *ctx;
	const struct fypal_role *r;
	struct fypal_style s;
	uint32_t gold;
	char want[64];

	ctx = ember(NULL);
	gold = fypal_ctx_color(ctx, "gold");
	r = fypal_ctx_role(ctx, "md.heading.2");
	CHECK(r && !strcmp(fypal_role_name(r), "md.heading.2"));
	fypal_ctx_resolve(ctx, r, &s);
	CHECK(s.fg == gold);
	CHECK(s.attrs_set == FYPAL_ATTR_BOLD);
	CHECK(s.bg == FYPAL_COLOR_UNSET);

	snprintf(want, sizeof(want), "\033[1;38;2;%u;%u;%um",
		 (gold >> 16) & 0xff, (gold >> 8) & 0xff, gold & 0xff);
	CHECK(!strcmp(fypal_role_on(ctx, r), want));
	CHECK(!strcmp(fypal_role_off(ctx, r), "\033[22;39m"));
	CHECK(!strcmp(fypal_ctx_on(ctx, "nonexistent"), ""));
	CHECK(!strcmp(fypal_role_on(ctx, NULL), ""));
	fypal_ctx_destroy(ctx);
}

static void test_role_fallback(void)
{
	struct fypal_ctx *ctx;
	const struct fypal_role *r;

	ctx = ember(NULL);
	r = fypal_ctx_role(ctx, "md.heading.7");
	CHECK(r && !strcmp(fypal_role_name(r), "md.heading"));
	r = fypal_ctx_role(ctx, "md.heading.2.extra.deep");
	CHECK(r && !strcmp(fypal_role_name(r), "md.heading.2"));
	/* a capture name falls back through its own hierarchy */
	r = fypal_ctx_role(ctx, "code.keyword.control.return");
	CHECK(r && !strcmp(fypal_role_name(r), "code.keyword"));
	CHECK(!fypal_ctx_role(ctx, "nothing.here"));
	CHECK(!fypal_ctx_role(ctx, ""));

	/* a cached miss is answered once the role exists */
	CHECK(!fypal_ctx_role(ctx, "late.role"));
	CHECK(!fypal_ctx_define_role(ctx, "late", "bold"));
	r = fypal_ctx_role(ctx, "late.role");
	CHECK(r && !strcmp(fypal_role_name(r), "late"));
	fypal_ctx_destroy(ctx);
}

static void test_role_inherit(void)
{
	struct fypal_ctx *ctx;
	struct fypal_style s;

	ctx = ember(NULL);
	CHECK(!fypal_ctx_define_role(ctx, "a", "fg=gold bold italic"));
	CHECK(!fypal_ctx_define_role(ctx, "a.b", "bg=raise -bold"));
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "a.b"), &s);
	CHECK(s.fg == fypal_ctx_color(ctx, "gold"));
	CHECK(s.bg == fypal_ctx_color(ctx, "raise"));
	CHECK(s.attrs_set == FYPAL_ATTR_ITALIC);

	/* base= replaces the dotted parent */
	CHECK(!fypal_ctx_define_role(ctx, "c.d", "base=ok underline"));
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "c.d"), &s);
	CHECK(s.fg == fypal_ctx_color(ctx, "green_strong"));
	CHECK(s.attrs_set == FYPAL_ATTR_UNDERLINE);
	CHECK(!strcmp(fypal_role_base(fypal_ctx_role(ctx, "c.d")), "ok"));

	/* a cycle ends at the depth limit instead of recursing forever */
	CHECK(!fypal_ctx_define_role(ctx, "x", "base=y fg=cyan"));
	CHECK(!fypal_ctx_define_role(ctx, "y", "base=x bold"));
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "x"), &s);
	CHECK(s.fg == fypal_ctx_color(ctx, "cyan"));
	CHECK(fypal_ctx_on(ctx, "y")[0] == '\033');

	/* literal colours, with blanks inside the parentheses */
	CHECK(!fypal_ctx_define_role(ctx, "lit", "fg=#102030 bg=oklch(0.5 0 0) "
				     "ul=default"));
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "lit"), &s);
	CHECK(s.fg == 0x102030);
	CHECK(FYPAL_COLOR_IS_RGB(s.bg));
	CHECK(s.ul == FYPAL_COLOR_DEFAULT);
	fypal_ctx_destroy(ctx);
}

static void test_role_caps(void)
{
	struct fypal_caps caps = {
		.depth = FYPAL_DEPTH_16,
		.attrs = FYPAL_ATTR_BOLD | FYPAL_ATTR_UNDERLINE,
		.underline_color = false,
	};
	struct fypal_ctx *ctx;

	ctx = ember(&caps);
	/* the underline colour and the italic are dropped, the rest stays */
	CHECK(!strcmp(fypal_ctx_on(ctx, "md.link"), "\033[4;96m"));
	CHECK(!strcmp(fypal_ctx_off(ctx, "md.link"), "\033[24;39m"));
	CHECK(!strcmp(fypal_ctx_on(ctx, "md.quote"), "\033[39m"));
	/* Diff rows keep their sign on terminals with only 16 colours. */
	CHECK(!strcmp(fypal_ctx_on(ctx, "diff.add"), "\033[42m"));
	CHECK(!strcmp(fypal_ctx_on(ctx, "diff.del"), "\033[41m"));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(!strcmp(fypal_ctx_on(ctx, "diff.add"), "\033[42m"));
	CHECK(!strcmp(fypal_ctx_on(ctx, "diff.del"), "\033[41m"));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_DARK);

	caps.depth = FYPAL_DEPTH_NONE;
	caps.attrs = 0;
	fypal_ctx_set_caps(ctx, &caps);
	CHECK(!strcmp(fypal_ctx_on(ctx, "md.heading.2"), ""));
	CHECK(!strcmp(fypal_ctx_off(ctx, "md.heading.2"), ""));

	caps.depth = FYPAL_DEPTH_256;
	caps.attrs = FYPAL_ATTR_ALL;
	caps.underline_color = true;
	fypal_ctx_set_caps(ctx, &caps);
	CHECK(strstr(fypal_ctx_on(ctx, "md.link"), ";58;5;") != NULL);
	CHECK(strstr(fypal_ctx_off(ctx, "md.link"), "59") != NULL);
	fypal_ctx_destroy(ctx);
}

static void test_role_yaml(void)
{
	struct fypal_ctx *ctx;
	struct fypal_style s;

	ctx = theme("colors: {a: '#aabbcc', b: '#010101'}\n"
		    "roles:\n"
		    "  one:\n"
		    "    fg: a\n"
		    "    attrs: [bold, italic]\n"
		    "    two: {bg: b, attrs: '-bold underline'}\n"
		    "  three: 'fg=b base=one'\n"
		    "  group:\n"
		    "    leaf: {fg: b}\n"
		    "    deep.er: {fg: a}\n"
		    "    2: {fg: a}\n");
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "one.two"), &s);
	CHECK(s.fg == 0xaabbcc && s.bg == 0x010101);
	CHECK(s.attrs_set == (FYPAL_ATTR_ITALIC | FYPAL_ATTR_UNDERLINE));
	fypal_ctx_resolve(ctx, fypal_ctx_role(ctx, "three"), &s);
	CHECK(s.fg == 0x010101);
	CHECK(s.attrs_set == (FYPAL_ATTR_BOLD | FYPAL_ATTR_ITALIC));
	/* a node without fields groups roles and is not one itself */
	CHECK(fypal_ctx_role(ctx, "group") == NULL);
	CHECK(fypal_ctx_role(ctx, "group.leaf") != NULL);
	CHECK(fypal_ctx_role(ctx, "group.deep.er") != NULL);
	CHECK(fypal_ctx_role(ctx, "group.2") != NULL);
	fypal_ctx_destroy(ctx);
}

static void test_role_invalidate(void)
{
	struct fypal_ctx *ctx;
	char dark[64];

	ctx = ember(NULL);
	snprintf(dark, sizeof(dark), "%s", fypal_ctx_on(ctx, "ref"));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_LIGHT);
	CHECK(strcmp(dark, fypal_ctx_on(ctx, "ref")));
	fypal_ctx_set_variant(ctx, FYPAL_VARIANT_DARK);
	CHECK(!strcmp(dark, fypal_ctx_on(ctx, "ref")));

	/* redefining a parent changes the child */
	CHECK(!fypal_ctx_define_role(ctx, "md.heading", "fg=ink underline"));
	CHECK(strstr(fypal_ctx_on(ctx, "md.heading.2"), "4;") != NULL);

	/* redefining a colour changes the roles that use it */
	CHECK(!fypal_ctx_define_color(ctx, "cyan", FYPAL_SECTION_ALL, "#000001"));
	CHECK(strstr(fypal_ctx_on(ctx, "ref"), "38;2;0;0;1") != NULL);
	fypal_ctx_destroy(ctx);
}

static void test_role_style_sgr(void)
{
	struct fypal_caps caps = {
		.depth = FYPAL_DEPTH_TRUECOLOR,
		.attrs = FYPAL_ATTR_ALL & ~FYPAL_ATTR_UNDERCURL,
		.underline_color = true,
	};
	struct fypal_style s = {
		.fg = 0x010203,
		.bg = FYPAL_COLOR_DEFAULT,
		.ul = FYPAL_COLOR_UNSET,
		.attrs_set = FYPAL_ATTR_UNDERCURL,
	};
	struct fypal_ctx *ctx;
	char on[64], off[64];

	ctx = fypal_ctx_create(&caps);
	CHECK(fypal_ctx_style_sgr(ctx, &s, on, sizeof(on), off, sizeof(off)) > 0);
	CHECK(!strcmp(on, "\033[4;38;2;1;2;3;49m"));
	CHECK(!strcmp(off, "\033[24;39;49m"));

	caps.attrs = FYPAL_ATTR_ALL;
	fypal_ctx_set_caps(ctx, &caps);
	fypal_ctx_style_sgr(ctx, &s, on, sizeof(on), off, sizeof(off));
	CHECK(!strcmp(on, "\033[4:3;38;2;1;2;3;49m"));
	fypal_ctx_destroy(ctx);
}

static void test_role_many(void)
{
	struct fypal_ctx *ctx;
	const struct fypal_role *r;
	char name[64];
	int i;

	/* enough roles to grow the hash several times */
	ctx = fypal_ctx_create(NULL);
	for (i = 0; i < 2000; i++) {
		snprintf(name, sizeof(name), "grp%d.role%d", i % 37, i);
		CHECK(!fypal_ctx_define_role(ctx, name, i & 1 ? "bold" : "italic"));
	}
	CHECK(fypal_ctx_role_count(ctx) == 2000);
	for (i = 0; i < 2000; i += 97) {
		snprintf(name, sizeof(name), "grp%d.role%d.leaf", i % 37, i);
		r = fypal_ctx_role(ctx, name);
		snprintf(name, sizeof(name), "grp%d.role%d", i % 37, i);
		CHECK(r && !strcmp(fypal_role_name(r), name));
	}
	fypal_ctx_destroy(ctx);
}

static void test_glyph_yaml(void)
{
	struct fypal_ctx *ctx;

	ctx = theme("glyphs:\n"
		    "  mark: \"?\"\n"
		    "  gutter:\n"
		    "    utf: \"|\"\n"
		    "    tool: {utf: \"\u2192\", ascii: \"->\"}\n"
		    "    deep.er: {utf: \"x\"}\n");
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "mark", false), "?"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "mark", true), "?"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.tool", false), "\u2192"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.tool", true), "->"));
	/* an undefined name answers with its nearest ancestor */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.tool.pending", true), "->"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.other", false), "|"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.deep.er", true), "x"));
	CHECK(fypal_ctx_glyph(ctx, "nothing", false) == NULL);
	CHECK(fypal_ctx_glyph_count(ctx) == 4);
	fypal_ctx_destroy(ctx);
}

/* A sequence is a run: item 0 is the glyph, and item N its child N. */
static void test_glyph_run(void)
{
	struct fypal_ctx *ctx;

	ctx = theme("glyphs:\n"
		    "  bar: [\" \", {utf: \"\u258f\", ascii: \"|\"}, \"\u258e\"]\n");
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "bar", false), " "));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "bar.1", false), "\u258f"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "bar.1", true), "|"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "bar.2", false), "\u258e"));
	/* past the end of the run answers with item 0 */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "bar.3", false), " "));
	CHECK(fypal_ctx_glyph_count(ctx) == 3);
	fypal_ctx_destroy(ctx);
}

static void test_glyph_api(void)
{
	struct fypal_ctx *ctx;
	bool found = false;
	const char *name;
	size_t i;

	ctx = fypal_ctx_create(NULL);
	CHECK(!fypal_ctx_define_glyph(ctx, "a.b", "\u25cf", "*"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "a.b", false), "\u25cf"));
	CHECK(!fypal_ctx_define_glyph(ctx, "a.b", "o", NULL));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "a.b", true), "o"));
	CHECK(fypal_ctx_glyph_count(ctx) == 1);
	for (i = 0; (name = fypal_ctx_glyph_name(ctx, i)); i++)
		found |= !strcmp(name, "a.b");
	CHECK(found);
	CHECK(fypal_ctx_define_glyph(ctx, "bad..name", "x", NULL) == -1);
	CHECK(fypal_ctx_define_glyph(ctx, "ok", NULL, "x") == -1);
	CHECK(strstr(fypal_ctx_error(ctx), "invalid glyph") != NULL);
	fypal_ctx_destroy(ctx);
}

static void test_glyph_errors(void)
{
	theme_fails("glyphs: [a]", "glyphs: must be a mapping", __LINE__);
	theme_fails("glyphs: {a: 1}",
		    "glyphs/a: must be a mapping, a sequence or a string",
		    __LINE__);
	theme_fails("glyphs: {a: [x, [y]]}",
		    "glyphs/a: an item of a run must be a mapping or a string",
		    __LINE__);
	theme_fails("glyphs: {a: [x, 1]}",
		    "glyphs/a.1: must be a mapping, a sequence or a string",
		    __LINE__);
	theme_fails("glyphs: {a: {ascii: x}}", "utf must be a string", __LINE__);
	theme_fails("glyphs: {a: {utf: x, ascii: [y]}}", "utf must be a string",
		    __LINE__);
}

static void test_ember_glyphs(void)
{
	struct fypal_ctx *ctx;
	double cols;

	ctx = ember(NULL);
	CHECK(!fypal_ctx_param(ctx, "gutter.cols", &cols) && cols == 3.0);
	CHECK(!strcmp(fypal_ctx_param_string(ctx, "md.code.rules"), "bubble-raise-faint"));
	CHECK(!strcmp(fypal_ctx_param_string(ctx, "image.align"), "center"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.tool", false), "\u25cf"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.tool", true), "*"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "gutter.result", true), "`-"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "md.bullet", false), "\u2022"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "md.task.open", true), "[ ]"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.pending", false), "\u25cf"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.pending.1", false), " "));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.pending", true), "*"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.pending.1", true), " "));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.ok", false), "\u25cf"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.fail", false), "\u25cf"));
	/* a frame the theme does not define answers with frame 0 */
	CHECK(fypal_ctx_glyph(ctx, "tool.pending.2", false) ==
	      fypal_ctx_glyph(ctx, "tool.pending", false));
	/* the bar of a window that a call read, on a raised track */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.fill", false), "\u2588"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.fill", true), "#"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.track", true), "."));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.left", false), "\u2595"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.right", false), "\u258f"));
	CHECK(fypal_ctx_role(ctx, "tool.meter.fill") &&
	      fypal_ctx_role(ctx, "tool.meter.track") &&
	      fypal_ctx_role(ctx, "tool.meter.edge") &&
	      fypal_ctx_role(ctx, "tool.meter.label"));
	CHECK(strcmp(fypal_role_on(ctx, fypal_ctx_role(ctx, "tool.meter.fill")),
		     fypal_role_on(ctx, fypal_ctx_role(ctx, "tool.meter.track"))));
	/* the partial cells: eighths from the left, a half or an eighth from the right */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.end.1", false), "\u258f"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.end.7", false), "\u2589"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.start.2", false), "\u2595"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "tool.meter.start.4", false), "\u2590"));
	/* the size of a patch takes the colours of the line numbers of a diff */
	CHECK(fypal_ctx_role(ctx, "tool.meter.add") &&
	      !strcmp(fypal_role_name(fypal_ctx_role(ctx, "tool.meter.add")),
		      "tool.meter.add") &&
	      !strcmp(fypal_role_on(ctx, fypal_ctx_role(ctx, "tool.meter.add")),
		      fypal_role_on(ctx, fypal_ctx_role(ctx, "diff.lineno.add"))));
	CHECK(fypal_ctx_role(ctx, "tool.meter.del") &&
	      !strcmp(fypal_role_on(ctx, fypal_ctx_role(ctx, "tool.meter.del")),
		      fypal_role_on(ctx, fypal_ctx_role(ctx, "diff.lineno.del"))));
	/* the states of a fleet member, each in its role */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "fleet.waiting", false), "\u25c6"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "fleet.idle", true), "."));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "fleet.ended", true), "-"));
	CHECK(fypal_ctx_role(ctx, "fleet.waiting") &&
	      !strcmp(fypal_role_on(ctx, fypal_ctx_role(ctx, "fleet.waiting")),
		      fypal_role_on(ctx, fypal_ctx_role(ctx, "prompt.asking"))));
	CHECK(fypal_ctx_role(ctx, "fleet.idle") && fypal_ctx_role(ctx, "fleet.ended"));
	/* the states of a todo: a glyph and a role each; a done todo is green */
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "todo.done", false), "\u2714"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "todo.progress", false), "\u25b6"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "todo.open", true), "[ ]"));
	CHECK(!strcmp(fypal_ctx_glyph(ctx, "todo.cancelled", true), "[-]"));
	CHECK(fypal_ctx_role(ctx, "todo.open") && fypal_ctx_role(ctx, "todo.progress") &&
	      fypal_ctx_role(ctx, "todo.cancelled"));
	CHECK(fypal_ctx_role(ctx, "todo.done") &&
	      !strcmp(fypal_role_on(ctx, fypal_ctx_role(ctx, "todo.done")),
		      fypal_role_on(ctx, fypal_ctx_role(ctx, "diff.lineno.add"))));
	fypal_ctx_destroy(ctx);
}

#ifdef FYPAL_TEST_PTY

/* The probe child runs as under GNU screen; the parent saw its queries. */
static bool pty_screen;
/* The parent interrupts the probe child with signals before it answers. */
static bool pty_signals;

static void on_alarm(int sig)
{
	(void)sig;
}
static bool pty_seen_screen;

/* What a probe in a child on a pseudo-terminal saw. */
struct probe_result {
	struct fypal_term term;
	char input[256];
	size_t input_len;
	char unknown[256];		/* the unknown replies, '|' after each */
	long ms;
	bool ok;
};

/*
 * Run fypal_probe_run() in a child whose controlling terminal is a new
 * pseudo-terminal, and play the terminal: wait for the DA1 query, then write
 * answer one byte at a time, so a reply arrives split over reads.
 */
static void probe_on_pty(const char *answer, size_t answer_len,
			 const char *timeout_ms, const char *extra,
			 struct probe_result *res)
{
	struct fypal_probe *pr;
	struct sigaction sa;
	struct timespec t0, t1, pause = { .tv_nsec = 1000000 };
	struct pollfd pfd;
	char seen[1024], name[128];
	const char *u;
	size_t used = 0, i, k, n2;
	ssize_t n;
	int master, slave, held, pipefd[2], status;
	pid_t pid;

	memset(res, 0, sizeof(*res));
	master = posix_openpt(O_RDWR | O_NOCTTY);
	if (master < 0 || grantpt(master) || unlockpt(master) ||
	    pipe(pipefd)) {
		fprintf(stderr, "pseudo-terminal: cannot make one\n");
		failures++;
		return;
	}
	/* a master with no open slave reads EIO: hold one until the end */
	snprintf(name, sizeof(name), "%s", ptsname(master));
	held = open(name, O_RDWR | O_NOCTTY);
	pid = fork();
	if (pid == 0) {
		close(master);
		close(held);
		close(pipefd[0]);
		setsid();
		slave = open(name, O_RDWR);
		if (slave < 0)
			_exit(1);
		ioctl(slave, TIOCSCTTY, 0);
		setenv("FYPAL_PROBE_TIMEOUT_MS", timeout_ms, 1);
		setenv("TERM", "xterm-256color", 1);
		unsetenv("TMUX");
		if (pty_screen)
			setenv("STY", "1.pts-0.host", 1);
		else
			unsetenv("STY");
		/* no SA_RESTART: a signal makes poll() and read() fail with
		 * EINTR */
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = on_alarm;
		sigaction(SIGUSR1, &sa, NULL);
		pr = fypal_probe_create();
		if (!pr || (extra && fypal_probe_add_query(pr, extra,
							   strlen(extra))))
			_exit(1);
		clock_gettime(CLOCK_MONOTONIC, &t0);
		fypal_probe_run(pr, -1);
		res->term = *fypal_probe_result(pr);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		res->ms = (t1.tv_sec - t0.tv_sec) * 1000 +
			  (t1.tv_nsec - t0.tv_nsec) / 1000000;
		res->input_len = fypal_probe_take_input(pr, res->input,
							sizeof(res->input));
		for (k = 0; k < fypal_probe_unknown_count(pr); k++) {
			u = fypal_probe_unknown(pr, k, &n2);
			n = (ssize_t)strlen(res->unknown);
			snprintf(res->unknown + n, sizeof(res->unknown) - (size_t)n,
				 "%.*s|", (int)n2, u);
		}
		fypal_probe_destroy(pr);
		res->ok = true;
		n = write(pipefd[1], res, sizeof(*res));
		_exit(n == (ssize_t)sizeof(*res) ? 0 : 1);
	}
	close(pipefd[1]);
	/* the query is written after the mode change, so the answer is raw */
	while (used < sizeof(seen) - 1) {
		pfd.fd = master;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, 30000) <= 0)
			break;
		n = read(master, seen + used, sizeof(seen) - 1 - used);
		if (n <= 0)
			break;
		used += (size_t)n;
		seen[used] = '\0';
		if (strstr(seen, "\033[c"))
			break;
	}
	if (extra && !strstr(seen, extra)) {
		fprintf(stderr, "the query of the application was not sent\n");
		failures++;
	}
	if (pty_screen)
		pty_seen_screen = strstr(seen, "\033P\033]11;?\a\033\\") &&
				  strstr(seen, "\033P\033[c\033\\") &&
				  !strstr(seen, "+q");
	else
		CHECK(strstr(seen, "\033]11;?\033\\") != NULL);
	CHECK(strstr(seen, "\033[c") != NULL);
	/* the child now waits in poll(): interrupt it there */
	for (i = 0; pty_signals && i < 50; i++) {
		kill(pid, SIGUSR1);
		nanosleep(&pause, NULL);
	}
	for (i = 0; i < answer_len; i++)
		CHECK(write(master, answer + i, 1) == 1);
	n = read(pipefd[0], res, sizeof(*res));
	if (n != (ssize_t)sizeof(*res))
		res->ok = false;
	waitpid(pid, &status, 0);
	close(held);
	close(pipefd[0]);
	close(master);
	if (!res->ok) {
		fprintf(stderr, "probe child gave no result\n");
		failures++;
	}
}

#define PROBE_ON_PTY(s, t, r)	probe_on_pty((s), sizeof(s) - 1, (t), NULL, (r))

static void test_probe_answer(void)
{
	struct probe_result r;

	PROBE_ON_PTY("\033]11;rgb:ffff/ffff/ffff\033\\"
		     "\033]10;rgb:12/34/56\a"
		     "\033[?2026;2$y"
		     "\033[?1u"
		     "\033[?62;22c", "30000", &r);
	CHECK(r.term.flags & FYPAL_TERM_PROBED);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(r.term.flags & FYPAL_TERM_BACKGROUND);
	CHECK(r.term.background == 0xffffff);
	CHECK(r.term.flags & FYPAL_TERM_FOREGROUND);
	CHECK(r.term.foreground == 0x123456);
	CHECK(r.term.flags & FYPAL_TERM_SYNC);
	CHECK(r.term.flags & FYPAL_TERM_KITTY_KEYS);
	CHECK(r.input_len == 0);
}

/* Graphics, the name, the pixel sizes and terminfo capabilities. */
static void test_probe_graphics(void)
{
	struct probe_result r;

	PROBE_ON_PTY("\033[?2027;3$y"
		     "\033[?2031;2$y"
		     "\033P>|xterm(390)\033\\"
		     "\033_Gi=31;OK\033\\"
		     "\033[?1;0;256S"
		     "\033[6;20;10t"
		     "\033[4;600;800t"
		     "\033P1+r524742=38\033\\"
		     "\033P0+r\033\\"
		     "\033P1+r536d756c78=1b\033\\"
		     "\033[?997;2n"
		     "\033[?64;1;4;22c", "30000", &r);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(r.term.flags & FYPAL_TERM_GRAPHEMES);
	CHECK(r.term.flags & FYPAL_TERM_GRAPHEMES_SET);
	CHECK(r.term.flags & FYPAL_TERM_THEME_REPORT);
	CHECK(!strcmp(r.term.name, "xterm(390)"));
	CHECK(r.term.flags & FYPAL_TERM_KITTY_GRAPHICS);
	CHECK(r.term.flags & FYPAL_TERM_SIXEL);
	CHECK(r.term.sixel_colors == 256);
	CHECK(r.term.da1_class == 64);
	CHECK((r.term.flags & FYPAL_TERM_CELL_PIXELS) &&
	      r.term.cell_width == 10 && r.term.cell_height == 20);
	CHECK((r.term.flags & FYPAL_TERM_WINDOW_PIXELS) &&
	      r.term.window_width == 800 && r.term.window_height == 600);
	CHECK(r.term.flags & FYPAL_TERM_TRUECOLOR);
	CHECK(r.term.flags & FYPAL_TERM_STYLED_UL);
	CHECK((r.term.flags & FYPAL_TERM_SCHEME) &&
	      (r.term.flags & FYPAL_TERM_SCHEME_LIGHT));
	CHECK(r.input_len == 0);
}

/* The input modes, the type, modifyOtherKeys, notifications, the palette. */
static void test_probe_modes(void)
{
	struct probe_result r;

	PROBE_ON_PTY("\033[?2027;2$y"
		     "\033[?1004;2$y"
		     "\033[?1006;2$y"
		     "\033[?1016;0$y"
		     "\033[?2004;2$y"
		     "\033[?2048;2$y"
		     "\033[?5522;2$y"
		     "\033P1+r4d73=1b\033\\"
		     "\033P1+r536d6f6c=1b\033\\"
		     "\033P1+r5375\033\\"
		     "\033[>1;4000;29c"
		     "\033[>4;2m"
		     "\033]99;i=fypal:p=?;a=focus:s=system,silent\033\\"
		     "\033]7501;?:states=idle,working,done,blocked,error\033\\"
		     "\033]4;1;rgb:cccc/0000/0000\033\\"
		     "\033]4;15;rgb:ff/ff/ff\a"
		     "\033[?62c", "30000", &r);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK((r.term.flags & FYPAL_TERM_GRAPHEMES) &&
	      !(r.term.flags & FYPAL_TERM_GRAPHEMES_SET));
	CHECK(r.term.flags & FYPAL_TERM_FOCUS_EVENTS);
	CHECK(r.term.flags & FYPAL_TERM_SGR_MOUSE);
	CHECK(!(r.term.flags & FYPAL_TERM_SGR_PIXEL_MOUSE));
	CHECK(r.term.flags & FYPAL_TERM_BRACKETED_PASTE);
	CHECK(r.term.flags & FYPAL_TERM_INBAND_RESIZE);
	CHECK(r.term.flags & FYPAL_TERM_KITTY_CLIPBOARD);
	CHECK(r.term.flags & FYPAL_TERM_CLIPBOARD);
	CHECK(r.term.flags & FYPAL_TERM_OVERLINE);
	CHECK(r.term.flags & FYPAL_TERM_STYLED_UL);
	CHECK((r.term.flags & FYPAL_TERM_DA2) && r.term.da2_type == 1 &&
	      r.term.da2_version == 4000);
	CHECK((r.term.flags & FYPAL_TERM_MODIFY_KEYS) &&
	      r.term.modify_other_keys == 2);
	CHECK(r.term.flags & FYPAL_TERM_NOTIFY);
	CHECK(r.term.flags & FYPAL_TERM_NOTIFY_SOUND);
	CHECK(r.term.flags & FYPAL_TERM_PROGRAM_STATUS);
	CHECK(r.term.ansi_known == ((1U << 1) | (1U << 15)));
	CHECK(r.term.ansi[1] == 0xcc0000 && r.term.ansi[15] == 0xffffff);
	CHECK(r.input_len == 0 && !r.unknown[0]);
}

/*
 * An added query is sent before DA1. An unparsed reply that no key can
 * produce is kept whole; a plain CSI sequence is typed input.
 */
static void test_probe_unknown(void)
{
	struct probe_result r;
	static const char answer[] =
		"\033]777;hello\033\\"
		"\033[>1;2x"
		"\033[18;24;80t"
		"\033[?62c";

	probe_on_pty(answer, sizeof(answer) - 1, "30000", "\033]777;?\033\\",
		     &r);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(!strcmp(r.unknown, "\033]777;hello\033\\|\033[>1;2x|"));
	CHECK(r.input_len == 11 && !memcmp(r.input, "\033[18;24;80t", 11));
}

/*
 * Under GNU screen the colour queries and DA1 are wrapped for screen to pass
 * on, no XTGETTCAP query is sent, and the outer terminal's DA1 ends the probe.
 */
static void test_probe_screen(void)
{
	struct probe_result r;

	pty_screen = true;
	PROBE_ON_PTY("\033]11;rgb:3030/0a0a/2424\a"
		     "\033[?64;22c", "30000", &r);
	pty_screen = false;
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(r.term.flags & FYPAL_TERM_MULTIPLEXER);
	CHECK((r.term.flags & FYPAL_TERM_BACKGROUND) &&
	      r.term.background == 0x300a24);
	CHECK(!strcmp(r.term.name, "screen"));
	CHECK(pty_seen_screen);
}

/* A signal during the probe does not end it. */
static void test_probe_eintr(void)
{
	struct probe_result r;

	pty_signals = true;
	PROBE_ON_PTY("\033]11;rgb:ffff/ffff/ffff\033\\"
		     "\033[?62;22c", "30000", &r);
	pty_signals = false;
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK((r.term.flags & FYPAL_TERM_BACKGROUND) &&
	      r.term.background == 0xffffff);
}

/* A terminal that answers only DA1 supports nothing else; no waiting. */
static void test_probe_da1_only(void)
{
	struct probe_result r;

	PROBE_ON_PTY("\033[?2026;0$y\033[?1;2c", "30000", &r);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(!(r.term.flags & (FYPAL_TERM_BACKGROUND | FYPAL_TERM_SYNC |
				FYPAL_TERM_KITTY_KEYS | FYPAL_TERM_SIXEL)));
	CHECK(r.ms < 10000);
}

/* Keys typed between the replies are kept, in order. */
static void test_probe_input(void)
{
	struct probe_result r;

	PROBE_ON_PTY("ab\033]11;rgb:0000/0000/0000\033\\\033[A\033[?62c",
		     "30000", &r);
	CHECK(r.term.flags & FYPAL_TERM_ANSWERED);
	CHECK(r.term.flags & FYPAL_TERM_BACKGROUND);
	CHECK(r.term.background == 0);
	CHECK(r.input_len == 5 && !memcmp(r.input, "ab\033[A", 5));
}

/* A terminal that does not answer ends the probe at the time limit. */
static void test_probe_silent(void)
{
	struct probe_result r;

	PROBE_ON_PTY("x\033", "300", &r);
	CHECK(r.term.flags & FYPAL_TERM_PROBED);
	CHECK(!(r.term.flags & FYPAL_TERM_ANSWERED));
	CHECK(r.input_len == 2 && !memcmp(r.input, "x\033", 2));
}

#else

static void test_probe_answer(void) { }
static void test_probe_graphics(void) { }
static void test_probe_modes(void) { }
static void test_probe_screen(void) { }
static void test_probe_eintr(void) { }
static void test_probe_unknown(void) { }
static void test_probe_da1_only(void) { }
static void test_probe_input(void) { }
static void test_probe_silent(void) { }

#endif

/* The variant of a result: the reported scheme, $COLORFGBG, the background. */
static void test_term_variant(void)
{
	struct fypal_term t = {
		.flags = FYPAL_TERM_PROBED | FYPAL_TERM_ANSWERED |
			 FYPAL_TERM_BACKGROUND,
		.background = 0xfafafa,
	};
	bool known;

	unsetenv("COLORFGBG");
	CHECK(fypal_term_variant(&t, &known) == FYPAL_VARIANT_LIGHT && known);
	t.background = 0x101010;
	CHECK(fypal_term_variant(&t, &known) == FYPAL_VARIANT_DARK && known);
	setenv("COLORFGBG", "0;15", 1);
	CHECK(fypal_term_variant(&t, &known) == FYPAL_VARIANT_LIGHT && known);
	/* a reported scheme wins over $COLORFGBG and the background */
	t.flags |= FYPAL_TERM_SCHEME;
	CHECK(fypal_term_variant(&t, &known) == FYPAL_VARIANT_DARK && known);
	t.flags |= FYPAL_TERM_SCHEME_LIGHT;
	t.background = 0x000000;
	setenv("COLORFGBG", "15;0", 1);
	CHECK(fypal_term_variant(&t, &known) == FYPAL_VARIANT_LIGHT && known);
	unsetenv("COLORFGBG");
	CHECK(fypal_term_variant(NULL, &known) == FYPAL_VARIANT_DARK && !known);
}

/* A probe runs one time; queries are added before it runs. */
static void test_probe_api(void)
{
	struct fypal_probe *pr;
	char buf[4];
	size_t len;

	CHECK(fypal_probe_add_query(NULL, "x", 1) == -1);
	CHECK(fypal_probe_run(NULL, -1) == -1);
	CHECK(fypal_probe_result(NULL) == NULL);
	CHECK(fypal_probe_take_input(NULL, buf, sizeof(buf)) == 0);
	CHECK(fypal_probe_unknown_count(NULL) == 0);
	CHECK(fypal_probe_unknown(NULL, 0, &len) == NULL);
	fypal_probe_destroy(NULL);

	pr = fypal_probe_create();
	CHECK(pr != NULL);
	CHECK(fypal_probe_add_query(pr, NULL, 1) == -1);
	CHECK(fypal_probe_add_query(pr, "\033[?996n", 7) == 0);
	/* no terminal: nothing is sent and the result has no flags */
	setenv("TERM", "dumb", 1);
	CHECK(fypal_probe_run(pr, -1) == 0);
	CHECK(fypal_probe_result(pr)->flags == 0);
	CHECK(fypal_probe_run(pr, -1) == -1);
	CHECK(fypal_probe_add_query(pr, "\033[c", 3) == -1);
	CHECK(fypal_probe_take_input(pr, buf, sizeof(buf)) == 0);
	CHECK(fypal_probe_unknown(pr, 0, &len) == NULL);
	fypal_probe_destroy(pr);
}

static const struct {
	const char *name;
	void (*fn)(void);
} tests[] = {
	{ "glyph_yaml", test_glyph_yaml },
	{ "glyph_run", test_glyph_run },
	{ "glyph_api", test_glyph_api },
	{ "glyph_errors", test_glyph_errors },
	{ "ember_glyphs", test_ember_glyphs },
	{ "lab_roundtrip", test_lab_roundtrip },
	{ "lch_reference", test_lch_reference },
	{ "gamut_map", test_gamut_map },
	{ "theme_builtin_text", test_theme_builtin_text },
	{ "variant_switch", test_variant_switch },
	{ "xterm256", test_xterm256 },
	{ "xterm256_entries", test_xterm256_entries },
	{ "xterm256_hue", test_xterm256_hue },
	{ "ansi16", test_ansi16 },
	{ "contrast", test_contrast },
	{ "sgr_rgb", test_sgr_rgb },
	{ "color_parse", test_color_parse },
	{ "theme_builtin", test_theme_builtin },
	{ "theme_expr", test_theme_expr },
	{ "theme_sections", test_theme_sections },
	{ "theme_errors", test_theme_errors },
	{ "theme_api", test_theme_api },
	{ "param_strings", test_param_strings },
	{ "theme_ground", test_theme_ground },
	{ "theme_ansi16", test_theme_ansi16 },
	{ "theme_terminal16", test_theme_terminal16 },
	{ "theme_file", test_theme_file },
	{ "ember_gamut", test_ember_gamut },
	{ "ember_ramp", test_ember_ramp },
	{ "ember_contrast", test_ember_contrast },
	{ "ember_focus", test_ember_focus },
	{ "ember_surface_contrast", test_ember_surface_contrast },
	{ "all_surface_contrast", test_all_surface_contrast },
	{ "ember_ground", test_ember_ground },
	{ "ember_wash_hue", test_ember_wash_hue },
	{ "role_lookup", test_role_lookup },
	{ "role_fallback", test_role_fallback },
	{ "role_inherit", test_role_inherit },
	{ "role_caps", test_role_caps },
	{ "role_yaml", test_role_yaml },
	{ "role_invalidate", test_role_invalidate },
	{ "role_style_sgr", test_role_style_sgr },
	{ "role_many", test_role_many },
	{ "probe_answer", test_probe_answer },
	{ "probe_graphics", test_probe_graphics },
	{ "probe_modes", test_probe_modes },
	{ "probe_unknown", test_probe_unknown },
	{ "probe_screen", test_probe_screen },
	{ "probe_eintr", test_probe_eintr },
	{ "probe_da1_only", test_probe_da1_only },
	{ "probe_input", test_probe_input },
	{ "probe_silent", test_probe_silent },
	{ "term_variant", test_term_variant },
	{ "probe_api", test_probe_api },
};

int main(int argc, char *argv[])
{
	size_t i;
	int ran = 0;

	for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (argc > 1 && strcmp(argv[1], tests[i].name))
			continue;
		tests[i].fn();
		ran++;
	}
	if (!ran) {
		fprintf(stderr, "no such test: %s\n", argv[1]);
		return 2;
	}
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
