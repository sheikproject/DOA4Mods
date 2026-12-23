/* Generated from outputs/default.bin (DOA4 Rev 1, title 544307D1) by hand-run script;
 * the plugin compares these words before it patches anything. */
#pragma once

typedef struct ExpectedCode { unsigned long addr; unsigned long words[4]; } ExpectedCode;

static const ExpectedCode EXPECTED_CODE[] = {
    {0x82402600, {0x7D8802A6, 0x486007ED, 0x9421FF70, 0x3D60830B}},  /* FileReadStart */
    {0x824026E8, {0x7D8802A6, 0x48600709, 0x9421FF80, 0x2F030001}},  /* FileReadPoll */
    {0x82402850, {0x7D8802A6, 0x9181FFF8, 0xFBC1FFE8, 0xFBE1FFF0}},  /* FileReadAbort */
    {0x82402910, {0x7D8802A6, 0x9181FFF8, 0xFBC1FFE8, 0xFBE1FFF0}},  /* FileReadError */
    {0x824029F0, {0x7D8802A6, 0x48600405, 0x9421FF80, 0x3D6082C4}},  /* FileGetSize */
    {0x82525E80, {0x7D8802A6, 0x484DCF6D, 0x9421FF70, 0x7C7D1B78}},  /* CselFillCounts */
};

/* pointer-table words that must hold these values (costume lists, resolve tables) */
typedef struct ExpectedWord { unsigned long addr, value; } ExpectedWord;
static const ExpectedWord EXPECTED_DATA[] = {
    {0x82C5E73C, 0x82C5E094}, {0x82C348C0, 0x82C34720}, {0x82C34928, 0x82C34804},  /* char 0: costume list, map, hair counts */
    {0x82C5E744, 0x82C5E0BC}, {0x82C348C4, 0x82C34724}, {0x82C3492C, 0x82C34808},  /* char 1: costume list, map, hair counts */
    {0x82C5E74C, 0x82C5E0EC}, {0x82C348C8, 0x82C3472C}, {0x82C34930, 0x82C34810},  /* char 2: costume list, map, hair counts */
    {0x82C5E754, 0x82C5E114}, {0x82C348CC, 0x82C34730}, {0x82C34934, 0x82C34814},  /* char 3: costume list, map, hair counts */
    {0x82C5E75C, 0x82C5E13C}, {0x82C348D0, 0x82C34734}, {0x82C34938, 0x82C34818},  /* char 4: costume list, map, hair counts */
    {0x82C5E764, 0x82C5E160}, {0x82C348D4, 0x82C34738}, {0x82C3493C, 0x82C3481C},  /* char 5: costume list, map, hair counts */
    {0x82C5E76C, 0x82C5E258}, {0x82C348D8, 0x82C34754}, {0x82C34940, 0x82C34824},  /* char 6: costume list, map, hair counts */
    {0x82C5E774, 0x82C5E280}, {0x82C348DC, 0x82C34758}, {0x82C34944, 0x82C34828},  /* char 7: costume list, map, hair counts */
    {0x82C5E77C, 0x82C5E2B8}, {0x82C348E0, 0x82C34760}, {0x82C34948, 0x82C34830},  /* char 8: costume list, map, hair counts */
    {0x82C5E784, 0x82C5E2D8}, {0x82C348E4, 0x82C34764}, {0x82C3494C, 0x82C34834},  /* char 9: costume list, map, hair counts */
    {0x82C5E78C, 0x82C5E2F8}, {0x82C348E8, 0x82C34768}, {0x82C34950, 0x82C34838},  /* char 10: costume list, map, hair counts */
    {0x82C5E794, 0x82C5E398}, {0x82C348EC, 0x82C34770}, {0x82C34954, 0x82C34840},  /* char 11: costume list, map, hair counts */
    {0x82C5E79C, 0x82C5E3C0}, {0x82C348F0, 0x82C34778}, {0x82C34958, 0x82C34844},  /* char 12: costume list, map, hair counts */
    {0x82C5E7A4, 0x82C5E540}, {0x82C348F4, 0x82C347C0}, {0x82C3495C, 0x82C3484C},  /* char 13: costume list, map, hair counts */
    {0x82C5E7AC, 0x82C5E570}, {0x82C348F8, 0x82C34774}, {0x82C34960, 0x82C34854},  /* char 14: costume list, map, hair counts */
    {0x82C5E7B4, 0x82C5E598}, {0x82C348FC, 0x82C347C8}, {0x82C34964, 0x82C34858},  /* char 15: costume list, map, hair counts */
    {0x82C5E7BC, 0x82C5E5E8}, {0x82C34900, 0x82C347DC}, {0x82C34968, 0x82C34860},  /* char 16: costume list, map, hair counts */
    {0x82C5E7C4, 0x82C5E5F8}, {0x82C34904, 0x82C347E0}, {0x82C3496C, 0x82C34864},  /* char 17: costume list, map, hair counts */
    {0x82C5E7CC, 0x82C5E610}, {0x82C34908, 0x82C347E4}, {0x82C34970, 0x82C34868},  /* char 18: costume list, map, hair counts */
    {0x82C5E7D4, 0x82C5E650}, {0x82C3490C, 0x82C347EC}, {0x82C34974, 0x82C34870},  /* char 19: costume list, map, hair counts */
    {0x82C5E7DC, 0x82C5E670}, {0x82C34910, 0x82C347F0}, {0x82C34978, 0x82C34874},  /* char 20: costume list, map, hair counts */
    {0x82C5E7E4, 0x82C5E6A8}, {0x82C34914, 0x82C347F4}, {0x82C3497C, 0x82C34878},  /* char 21: costume list, map, hair counts */
    {0x82C5E7EC, 0x82C5E6F8}, {0x82C34918, 0x831A649F}, {0x82C34980, 0x82C34884},  /* char 22: costume list, map, hair counts */
    {0x82C5E7F4, 0x82C5E160}, {0x82C3491C, 0x831A649F}, {0x82C34984, 0x82C34884},  /* char 23: costume list, map, hair counts */
    {0x82C5E7FC, 0x82C5E720}, {0x82C34920, 0x82C34800}, {0x82C34988, 0x82C34880},  /* char 24: costume list, map, hair counts */
};
