#ifndef LOCKINA_PROGRESS_H
#define LOCKINA_PROGRESS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "lockina_link.h"

#define LL_PROGRESS_LEN 16U
#define LL_XP_PER_LEVEL 60U
#define LL_ALERT_SLOTS 8U
/* UNKNOWN means an upload may have reached Telegram. Do not auto-resend it. */
enum { LL_NOTIFY_QUEUED=0, LL_NOTIFY_SENT=1, LL_NOTIFY_FAILED=2,
       LL_NOTIFY_UNKNOWN=3 };
enum { LL_OWNER_UNKNOWN=0, LL_OWNER_NONE=1, LL_OWNER_MATCH=2,
       LL_OWNER_OTHER=3, LL_OWNER_ENROLLING=4, LL_OWNER_SAVED=5,
       LL_OWNER_RETRY=6, LL_OWNER_UNAVAILABLE=7 };
enum { LL_FACE_IDENTIFY=1, LL_FACE_ENROL=2, LL_FACE_CANCEL=3 };
#define LL_FACE_COMMAND_LEN 2U
#define LL_IDENTITY_LEN 4U

typedef struct {
    uint32_t episode_id;
    uint32_t session_study_s;
    uint32_t total_xp;
    uint32_t session_xp;
} ll_progress_t;
static inline uint32_t ll_pet_level(uint32_t xp) { return 1U + xp / LL_XP_PER_LEVEL; }
static inline unsigned ll_pet_stage(uint32_t level) { return level < 3U ? 0U : (level < 5U ? 1U : 2U); }
static inline void ll_progress_encode(uint8_t out[LL_PROGRESS_LEN], const ll_progress_t *p)
{
    ll_put_u32(out,p->episode_id); ll_put_u32(out+4,p->session_study_s);
    ll_put_u32(out+8,p->total_xp); ll_put_u32(out+12,p->session_xp);
}
static inline bool ll_progress_decode(ll_progress_t *p,const uint8_t *in,size_t len)
{
    if (!p || !in || len != LL_PROGRESS_LEN) return false;
    p->episode_id=ll_get_u32(in); p->session_study_s=ll_get_u32(in+4);
    p->total_xp=ll_get_u32(in+8); p->session_xp=ll_get_u32(in+12); return true;
}
static inline bool ll_progress_equal(const ll_progress_t *a,const ll_progress_t *b)
{
    return a->episode_id==b->episode_id && a->session_study_s==b->session_study_s &&
           a->total_xp==b->total_xp && a->session_xp==b->session_xp;
}
static inline bool ll_progress_caption(char *out,size_t size,const ll_progress_t *p,bool photo)
{
    int n=snprintf(out,size,
        "LOCKINA: Study paused\nYou stepped away during this session.\n\n"
        "Study time this session: %lu min %lu sec\n"
        "XP earned this session: +%lu\nPet XP: %lu\nPet level: %lu\n\n"
        "Come back and tap LOCKINA to resume.%s\nAbsence episode: %lu",
        (unsigned long)(p->session_study_s/60U),(unsigned long)(p->session_study_s%60U),
        (unsigned long)p->session_xp,(unsigned long)p->total_xp,
        (unsigned long)ll_pet_level(p->total_xp),photo ? "" : "\nPhoto unavailable.",
        (unsigned long)p->episode_id);
    return n>=0 && (size_t)n<size;
}
/* FR26: the end-of-session message. Same snapshot as an absence alert; the
 * episode field is a summary id from the same counter, so the XIAO's
 * duplicate guard covers it too.
 */
static inline bool ll_summary_caption(char *out,size_t size,const ll_progress_t *p)
{
    int n=snprintf(out,size,
        "LOCKINA: Session finished\nNice work today.\n\n"
        "Study time this session: %lu min %lu sec\n"
        "XP earned this session: +%lu\nPet XP: %lu\nPet level: %lu\n\n"
        "Session summary: %lu",
        (unsigned long)(p->session_study_s/60U),(unsigned long)(p->session_study_s%60U),
        (unsigned long)p->session_xp,(unsigned long)p->total_xp,
        (unsigned long)ll_pet_level(p->total_xp),(unsigned long)p->episode_id);
    return n>=0 && (size_t)n<size;
}
/* Pure state helper. The XIAO caller serializes access with a mutex. */
typedef struct { bool used; ll_progress_t progress; uint8_t status; uint32_t order; } ll_alert_entry_t;
typedef struct {
    ll_alert_entry_t entry[LL_ALERT_SLOTS];
    uint32_t order;
    /* Archived episode IDs from this Pico are monotonic across normal reboots. */
    uint32_t retired_through;
    bool have_retired;
} ll_alert_book_t;
static inline int ll_alert_find(const ll_alert_book_t *b,uint32_t episode)
{
    for(unsigned i=0;i<LL_ALERT_SLOTS;i++)
        if(b->entry[i].used && b->entry[i].progress.episode_id==episode) return (int)i;
    return -1;
}
/* Queued jobs are still owned by the workers. Any terminal slot can be reused. */
static inline int ll_alert_slot(const ll_alert_book_t *b)
{
    int oldest=-1;
    for(unsigned i=0;i<LL_ALERT_SLOTS;i++) {
        if(!b->entry[i].used) return (int)i;
        if(b->entry[i].status==LL_NOTIFY_QUEUED) continue;
        if(oldest<0 || b->entry[i].order<b->entry[(unsigned)oldest].order) oldest=(int)i;
    }
    return oldest;
}

/* Keep a durable replay guard when detailed delivery history is reclaimed. */
static inline void ll_alert_retire(ll_alert_book_t *book, unsigned slot)
{
    const ll_alert_entry_t *entry = &book->entry[slot];
    if (entry->used &&
        (entry->status == LL_NOTIFY_SENT || entry->status == LL_NOTIFY_UNKNOWN) &&
        (!book->have_retired || entry->progress.episode_id > book->retired_through)) {
        book->retired_through = entry->progress.episode_id;
        book->have_retired = true;
    }
}

static inline bool ll_alert_is_retired(const ll_alert_book_t *book, uint32_t episode)
{
    return book->have_retired && episode <= book->retired_through;
}
#endif
