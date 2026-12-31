/* The SDP server (src/a2dp/sdp.c): what a speaker reads before it opens AVDTP */
#include "check.h"
#include "sdp.h"

#include <string.h>

static int contains(const uint8_t *buf, int len, const uint8_t *pat, int plen)
{
    for (int i = 0; i + plen <= len; i++)
        if (memcmp(buf + i, pat, (size_t)plen) == 0) return 1;
    return 0;
}

static void test_sdp_answer_searchAttrAudioSource_returnsRecord(void)
{
    /* arrange: ServiceSearchAttributeRequest for AudioSource (0x110A), every attribute */
    const uint8_t req[] = { 0x06, 0x00, 0x01, 0x00, 0x0F,
                            0x35, 0x03, 0x19, 0x11, 0x0A,
                            0x01, 0x00,
                            0x35, 0x05, 0x0A, 0x00, 0x00, 0xFF, 0xFF,
                            0x00 };
    uint8_t out[300];

    /* act */
    int n = sdp_answer(req, sizeof(req), out, sizeof(out));

    /* assert */
    const uint8_t avdtp_psm[] = { 0x19, 0x01, 0x00, 0x09, 0x00, 0x19 };
    const uint8_t profile[] = { 0x19, 0x11, 0x0D, 0x09, 0x01, 0x03 };
    CHECK(n > 20 && out[0] == 0x07, "a ServiceSearchAttributeResponse, n %d id 0x%02x", n, out[0]);
    CHECK(out[1] == 0x00 && out[2] == 0x01, "the transaction id comes back");
    CHECK(((out[3] << 8) | out[4]) == n - 5, "the parameter length matches");
    CHECK(contains(out, n, avdtp_psm, sizeof(avdtp_psm)), "the record says L2CAP PSM 0x0019");
    CHECK(contains(out, n, profile, sizeof(profile)), "the record says A2DP 1.3");
    CHECK(out[n - 1] == 0x00, "no continuation");
}

static void test_sdp_answer_searchOtherUuid_emptyList(void)
{
    /* arrange: a search for Handsfree (0x111E), which we do not offer */
    const uint8_t req[] = { 0x06, 0x00, 0x02, 0x00, 0x0F,
                            0x35, 0x03, 0x19, 0x11, 0x1E,
                            0x01, 0x00,
                            0x35, 0x05, 0x0A, 0x00, 0x00, 0xFF, 0xFF,
                            0x00 };
    uint8_t out[300];

    /* act */
    int n = sdp_answer(req, sizeof(req), out, sizeof(out));

    /* assert */
    const uint8_t want[] = { 0x07, 0x00, 0x02, 0x00, 0x05, 0x00, 0x02, 0x35, 0x00, 0x00 };
    CHECK(n == (int)sizeof(want) && memcmp(out, want, sizeof(want)) == 0, "an empty attribute list, n %d", n);
}

static void test_sdp_answer_search128bitUuid_matches(void)
{
    /* arrange: ServiceSearchRequest with the 128-bit form of 0x110A */
    const uint8_t req[] = { 0x02, 0x00, 0x03, 0x00, 0x16,
                            0x35, 0x11, 0x1C, 0x00, 0x00, 0x11, 0x0A, 0x00, 0x00, 0x10, 0x00,
                            0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB,
                            0x00, 0x10, 0x00 };
    uint8_t out[300];

    /* act */
    int n = sdp_answer(req, sizeof(req), out, sizeof(out));

    /* assert */
    CHECK(n == 14, "a ServiceSearchResponse with one handle, n %d", n);
    CHECK(out[0] == 0x03 && out[6] == 1 && out[8] == 1, "one record found");
    CHECK(out[9] == 0x00 && out[10] == 0x01 && out[11] == 0x00 && out[12] == 0x01, "our record handle 0x00010001");
}

static void test_sdp_answer_unknownPdu_errorResponse(void)
{
    /* arrange */
    const uint8_t req[] = { 0x09, 0x00, 0x04, 0x00, 0x00 };
    uint8_t out[300];

    /* act */
    int n = sdp_answer(req, sizeof(req), out, sizeof(out));

    /* assert */
    CHECK(n == 7 && out[0] == 0x01 && out[6] == 0x03, "an Error Response with Invalid Request Syntax");
}

static void test_sdp_answer_minimumMtu_boundary(void)
{
    /* arrange: a search for Handsfree (0x111E), answered with an empty list */
    const uint8_t req[] = { 0x06, 0x00, 0x02, 0x00, 0x0F,
                            0x35, 0x03, 0x19, 0x11, 0x1E,
                            0x01, 0x00,
                            0x35, 0x05, 0x0A, 0x00, 0x00, 0xFF, 0xFF,
                            0x00 };
    uint8_t out[48];

    /* act */
    int at_min = sdp_answer(req, sizeof(req), out, 48);
    int below = sdp_answer(req, sizeof(req), out, 47);

    /* assert */
    CHECK(at_min == 10, "an answer at MTU 48, n %d", at_min);
    CHECK(below == 0, "no answer below MTU 48, n %d", below);
}

static void test_sdp_answer_smallMtu_continues(void)
{
    /* arrange: every attribute of AudioSource, in one answer and in 48-byte parts */
    uint8_t req[24] = { 0x06, 0x00, 0x05, 0x00, 0x0F, 0x35, 0x03, 0x19, 0x11, 0x0A, 0x01, 0x00,
                        0x35, 0x05, 0x0A, 0x00, 0x00, 0xFF, 0xFF, 0x00 };
    uint8_t whole[300], part[48], joined[300];
    sdp_answer(req, 20, whole, sizeof(whole));
    int got = 0, parts = 0, rlen = 20;

    /* act */
    while (parts < 10) {
        int n = sdp_answer(req, rlen, part, sizeof(part));
        if (n < 8 || n > 48 || part[0] != 0x07) break;
        int count = part[5] << 8 | part[6];
        memcpy(joined + got, part + 7, (size_t)count);
        got += count;
        parts++;
        if (part[7 + count] == 0) break;
        memcpy(req + 19, part + 7 + count, 3);
        req[4] = 0x11;
        rlen = 22;
    }

    /* assert */
    CHECK(parts > 1, "the record needs several parts, got %d", parts);
    CHECK(got == (whole[5] << 8 | whole[6]) && memcmp(joined, whole + 7, (size_t)got) == 0,
          "the parts join to the whole record, %d bytes", got);
}

int main(void)
{
    test_sdp_answer_searchAttrAudioSource_returnsRecord();
    test_sdp_answer_searchOtherUuid_emptyList();
    test_sdp_answer_search128bitUuid_matches();
    test_sdp_answer_unknownPdu_errorResponse();
    test_sdp_answer_minimumMtu_boundary();
    test_sdp_answer_smallMtu_continues();
    return REPORT("test_sdp");
}
