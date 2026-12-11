/*
 * pn_font.c - Wingtip's stroke font.
 *
 * Each glyph is a set of polylines on an 8 x 12 grid, origin bottom left. A point is two
 * hex digits (x 0-8, y 0-c); points in a run are joined; a space lifts the pen. Corners
 * are cut at 45 degrees, which keeps the letters open and readable at small sizes on a
 * dark display. Monospaced, capitals only (lower case is drawn as upper case).
 */
#include "pn_raster.h"

#include <stddef.h>

static const struct {
    char ch;
    const char *strokes;
} glyphs[] = {
    {' ', ""},
    {'A', "000a2c6c8a80 0686"},
    {'B', "000c6c8a886606 6684826000"},
    {'C', "8a6c2c0a02206082"},
    {'D', "000c5c89835000"},
    {'E', "8c0c0080 0656"},
    {'F', "8c0c00 0656"},
    {'G', "8a6c2c0a022060828646"},
    {'H', "000c 808c 0686"},
    {'I', "2c6c 4c40 2060"},
    {'J', "8c82602002"},
    {'K', "000c 8c0680"},
    {'L', "0c0080"},
    {'M', "000c468c80"},
    {'N', "000c808c"},
    {'O', "2060828a6c2c0a0220"},
    {'P', "000c6c8a886606"},
    {'Q', "2060828a6c2c0a0220 4482"},
    {'R', "000c6c8a886606 4680"},
    {'S', "8a6c2c0a0826668482602002"},
    {'T', "0c8c 4c40"},
    {'U', "0c022060828c"},
    {'V', "0c408c"},
    {'W', "0c2046608c"},
    {'X', "0c80 008c"},
    {'Y', "0c46 8c46 4640"},
    {'Z', "0c8c0080"},
    {'0', "3050727a5c3c1a1230"},
    {'1', "2a4c40 2060"},
    {'2', "0a2c6c8a870080"},
    {'3', "0a2c6c8a886636 668482602002"},
    {'4', "6c0484 6c60"},
    {'5', "8c0c07678582602002"},
    {'6', "6c2c0a02206082856707"},
    {'7', "0c8c8a20"},
    {'8', "26080a2c6c8a88662604022060828466"},
    {'9', "2060828a6c2c0a072585"},
    {'+', "1676 4943"},
    {'-', "1676"},
    {'.', "4040"},
    {',', "4140 4130"},
    {':', "4343 4949"},
    {'/', "107c"},
    {'\'', "4c49"},
    {'(', "6c393360"},
    {')', "2c595320"},
    {'<', "7a1672"},
    {'>', "1a7612"},
    {'=', "1474 1878"},
    {'?', "0a2c6c8a876545 4140"},
    {'_', "0080"},
};

const char *pn_glyph(char ch)
{
    for (size_t i = 0; i < sizeof glyphs / sizeof glyphs[0]; i++)
        if (glyphs[i].ch == ch)
            return glyphs[i].strokes;
    return NULL;
}
