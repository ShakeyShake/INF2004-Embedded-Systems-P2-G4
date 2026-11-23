#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "lockina_progress.h"
int main(void)
{
    uint8_t wire[LL_PROGRESS_LEN];
    ll_progress_t p={0x12345678U,1935U,152U,32U},q={0};
    ll_progress_encode(wire,&p);assert(wire[0]==0x78U && wire[3]==0x12U);
    assert(LL_PROGRESS_LEN<=LL_MAX_PAYLOAD);
    assert(ll_progress_decode(&q,wire,sizeof wire));assert(ll_progress_equal(&p,&q));
    assert(!ll_progress_decode(&q,wire,4));assert(!ll_progress_decode(NULL,wire,16));
    assert(ll_pet_level(0)==1 && ll_pet_level(59)==1 && ll_pet_level(60)==2);
    assert(ll_pet_stage(1)==0 && ll_pet_stage(2)==0 && ll_pet_stage(3)==1 && ll_pet_stage(4)==1 && ll_pet_stage(5)==2);
    char caption[512];assert(ll_progress_caption(caption,sizeof caption,&p,true));
    assert(strstr(caption,"32 min 15 sec") && strstr(caption,"Pet level: 3"));
    assert(!strstr(caption,"Photo unavailable"));
    assert(ll_progress_caption(caption,sizeof caption,&p,false));assert(strstr(caption,"Photo unavailable"));
    assert(!ll_progress_caption(caption,8,&p,true));
    ll_progress_t max={UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    assert(ll_progress_caption(caption,sizeof caption,&max,false));
    /* FR26 summary: time, XP gained, total XP and level. */
    assert(ll_summary_caption(caption,sizeof caption,&p));
    assert(strstr(caption,"Session finished") && strstr(caption,"32 min 15 sec"));
    assert(strstr(caption,"+32") && strstr(caption,"Pet XP: 152") && strstr(caption,"Pet level: 3"));
    assert(!strstr(caption,"stepped away"));
    assert(ll_summary_caption(caption,sizeof caption,&max));
    assert(!ll_summary_caption(caption,8,&p));
    assert(ll_type_needs_ack(LL_NOTIFY_SUMMARY));
    ll_alert_book_t book={0};assert(ll_alert_find(&book,1)==-1 && ll_alert_slot(&book)==0);
    for(unsigned i=0;i<LL_ALERT_SLOTS;i++) {
        book.entry[i]=(ll_alert_entry_t){true,{i+1U,0,0,0},LL_NOTIFY_QUEUED,i};
    }
    assert(ll_alert_slot(&book)==-1);assert(ll_alert_find(&book,4)==3);
    for (unsigned i = 0; i < LL_ALERT_SLOTS; ++i) {
        book.entry[i].status = LL_NOTIFY_UNKNOWN;
    }
    for (unsigned i = 0; i < 2U * LL_ALERT_SLOTS; ++i) {
        const int slot = ll_alert_slot(&book);
        assert(slot >= 0);
        const uint32_t archived = book.entry[(unsigned)slot].progress.episode_id;
        ll_alert_retire(&book, (unsigned)slot);
        assert(ll_alert_is_retired(&book, archived));
        assert(ll_alert_is_retired(&book, 1U));
        const uint32_t next = LL_ALERT_SLOTS + i + 1U;
        assert(!ll_alert_is_retired(&book, next));
        book.entry[(unsigned)slot] = (ll_alert_entry_t){
            true, {next, 0U, 0U, 0U}, LL_NOTIFY_UNKNOWN, next
        };
        assert(ll_alert_find(&book, archived) == -1);
    }
    const unsigned slot = (unsigned)ll_alert_slot(&book);
    const uint32_t episode = book.entry[slot].progress.episode_id;
    book.entry[slot].status = LL_NOTIFY_FAILED;
    ll_alert_retire(&book, slot);
    assert(!ll_alert_is_retired(&book, episode));
    book.entry[slot].status = LL_NOTIFY_SENT;
    ll_alert_retire(&book, slot);
    assert(ll_alert_is_retired(&book, episode));
    ll_progress_t frozen=p;p.total_xp++;assert(!ll_progress_equal(&p,&frozen));
    assert(ll_type_needs_ack(LL_NOTIFY_ABSENCE));assert(ll_type_needs_ack(LL_NOTIFY_STATUS));
    assert(ll_type_needs_ack(LL_FACE));assert(ll_type_needs_ack(LL_IDENTITY));
    puts("Progress protocol, captions, stage boundaries and alert-book tests passed.");return 0;
}
