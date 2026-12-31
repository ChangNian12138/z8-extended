/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef BIRD_TUNE_H
#define BIRD_TUNE_H

#define SIGMAS 3.0
#define SURE 1.28
#define SURE_STAYS .5
#define WRONG .1
#define BY_CHANCE .05

#define KEPT 10

#define LOOK_PX 384.0
#define SOURCE_PX 1024.0

static const double LOW[2] = { -5, -1 };
static const double SMALLEST[6] = { 8, 8, 1, 1, 8, 8 };
#define LIVES 450
#define LIVES_SURE 700
#define ASIDE 600
#define HEAD_LEAST 500
#define HEAD_SURE 750
#define HEAD_LONE 600
#define HEAD_SAYS 4e-4
#define HEAD_SURE_SAYS .016
#define EYE_STEP 27
#define EYE_MOST 3
static const double EYE_EVEN[2] = { 878, 848 };
static const double EYE_NONE[2] = { .9, 1.5 };
#define SCATTER .07
#define SLACK_MS 900
#define FITS 1.2
#define TIE .7
#define ALIKE 1.6
#define SPREADS 3.0
#define SAME .6
#define GUST_MS 50.0
#define UNKNOWN_MS 5.0
#define OWN_LEAPS 6e-5
#define SPEEDS_UP_MS 170.0
#define WALKS_MS (SPEEDS_UP_MS / 10)
#define SURE_WAY .25
#define LONG_STEP 32
#define PUSH_LASTS 100.0
#define OVERRULED 6
#define STIRS .25
#define BEYOND 4.5
#define STILL .01
#define SCENE .5
#define FOLLOWS .25
#define GREY .02f
#define FLIES_MS 150.0
#define WAFTS .003
#define NOD .4
#define SIZE_PACE .3
#define VISIT_ZOOM 1.5
#define FOLLOW_FILL 3.0
#define FOLLOW_ZOOM 1.5

#define FINDER_SHARE .5
#define LOOK_SHARE .7
#define ALIKE_MS 62.6
#define NEWS_APART .379
#define APART_MS 50
#define SETTLED_MS 100
#define FORGETS_MS 1000.0
#define LEAST -1.8
#define TOP 5.0
#define TRUST 1.0
#define YES 0.0
#define OFF -1.0
#define BLIND_LOOKS 2
#define VISIT -1.5
#define PLAIN 500.0
#define SURE_LOOKS 3
#define SURELY 1.5
#define VIE_AHEAD .6

#define COVERED_MS 250.0

#define BIRD_PX 120.0
#define PAST 2.0
#define LOOK_MS 58.0
#define LOOKS 6.0
#define LASTS 150
#define MARGIN .25
#define WIDEN .5
#define GUEST 0.0
#define IDLE_ZOOM 2.5
#define IDLE_TILES 3
static const double AGAIN[4] = { 1, .75, 1.35, 1.8 };
static const double VIEWS[2] = { 1, .7 };

#define BLUR_PACE .5
#define BLURRED .1
#define BLUR_LEAST .05
#define BLUR_SAYS 5.0
#define BLUR_NONE .004
#define SHARPER 1.5
#define LOOK_ERRS .25
#define SPOT .02

#define TURNS_MS 1000.0
#define SIDE_NEAR .22
#define SIDE_TOP 4.0
#define SIDE_GONE .05
#define SIDE_GOES .3
#define SPEAKS_LOW .1
#define SPEAKS_MOST 2.5
#define ALONE .4
#define LEADS 1.2

#define EYE_PX 48.0
#define EYE_BLUR .17
#define EYE_LEAST .2
#define EYE_SHARE .4
#define EYE_SURE 2.3

#define TRY_LEAST -2.0
#define TRY_LOOKS 2

#define RING 1.6
#define SHRINK .85
#define PX 4.35
#define SHORTEST 100000.0
#define FROM_FRONT .5
#define ROUND .08
#define ROUNDER .35
#define NECK_NEAR .4
#define NECK_FAR 1.4
#define NARROW 1.2
#define GROUP_LEAST .5
#define GROUP_SHARE .12
#define SOFT .1
#define OLD .6
#define KEEP 2.5
#define LINE_ERRS .08
#define LINE_LEAST 44.0
#define SHAPE 330.0
#define NOISE_TRUST 2
#define NOISE_LEAST 16.0
#define NOISE_MOST 700.0
#define RECENT 300
#define TREMOR 30.0
#define TRIPLES 60
#define LESS 2.0
#define YOUNG 2
#define GAPS 3

#define SWING 1e6
#define STEADY 5e5
#define TURNS 4.5e6
#define CALM 1e4
#define WALKS 5e5
#define FLIGHT 1e7
#define FALLS 9.8e6
static const double KEEPS_MS[2][3] = { { 30000, 500, 300 }, { 10000, 2000, 300 } };
#define GATE 6.0
#define TIGHT .5
#define ASTRAY .05
#define WILD 2.6

#define SHARP (3 * PX)
#define DEADBAND .2
#define UNSURE .5

#define EACH_MOST 200.0
#define ANYWHERE 1e12
#define LOOKS_FIRST 5.2
#define LOOKS_DARK 4.0
#define STANDS 4
#define SHAKES 6
#define GRAIN_GREY 2.0

#endif
