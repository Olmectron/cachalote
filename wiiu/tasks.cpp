// The system's queues of tasks: functions of the program's in a row, each with two arguments, that whoever comes runs, one after another, on as many of
// its processors as come at once. They stay in the queue when they're done, for it to be run again.
#include "cafe.h"

u32 code_room(u32 words);
void go_to(Cpu &c, u32 pc);

namespace {
enum : u32 { NEW = 1, READY = 2, STOPPING = 4, STOPPED = 8, OVER = 16 };  // a queue
enum : u32 { TASK_NEW = 1, TASK_READY = 2, TASK_RUNS = 4, TASK_OVER = 8 };
struct Task { b32 self, queue, state, function, a, b, result, core; b64 took; b32 user; };
struct Queue { b32 self, state, tasks, ready, running, unknown, over, unknown2[2], next, unknown3[2], count, unknown4, list, room, lock[4]; };
static_assert(sizeof(Task) == 0x30 && offsetof(Task, took) == 0x20 && sizeof(Queue) == 0x50 && offsetof(Queue, next) == 0x24 && offsetof(Queue, count) == 0x30 && offsetof(Queue, list) == 0x38);

void now_is(Queue *q, u32 state) { if (q->state != state) q->state = state, wake(ea(q)); }

void MPInitTaskQ(Queue *q, u32 list, u32 room) { memset(q, 0, sizeof *q), q->self = ea(q), q->state = NEW, q->list = list, q->room = room; }
u32 MPTermTaskQ(Queue *) { return 1; }
void MPInitTask(Task *t, u32 function, u32 a, u32 b) { memset(t, 0, offsetof(Task, user) + 4), t->self = ea(t), t->state = TASK_NEW, t->function = function, t->a = a, t->b = b, t->core = CORES; }
u32 MPTermTask(Task *) { return 1; }
u32 MPEnqueTask(Queue *q, Task *t) {
    if (q->count >= q->room || t->state != TASK_NEW) return 0;
    at<b32>(q->list)[q->count] = ea(t), t->queue = ea(q), t->state = TASK_READY;
    q->count += 1, q->tasks += 1, q->ready += 1;
    if (q->state == OVER) now_is(q, READY);
    return 1;
}
// (the next ones to be run: whoever takes them runs them, one by one, and they're still the queue's)
u32 MPDequeTasks(Queue *q, b32 *to, u32 most) {
    u32 n = 0;
    for (; n < most && q->state == READY && q->next < q->count; n++) to[n] = at<b32>(q->list)[q->next], q->next += 1;
    return n;
}
u32 MPDequeTask(Queue *q) { b32 t; return MPDequeTasks(q, &t, 1) ? (u32)t : 0; }
u32 MPStartTaskQ(Queue *q) { if (q->state != NEW && q->state != STOPPED) return 0; return now_is(q, READY), 1; }
u32 MPStopTaskQ(Queue *q) { if (q->state != READY) return 0; return now_is(q, q->running ? STOPPING : STOPPED), 1; }
u32 MPResetTaskQ(Queue *q) {
    if (q->state != OVER && q->state != STOPPED) return 0;
    for (u32 k = 0; k < q->count; k++) { Task *t = at<Task>(at<b32>(q->list)[k]); t->state = TASK_READY, t->result = 0, t->core = CORES, t->took = 0; }
    q->next = q->running = q->over = 0, q->tasks = q->ready = q->count, q->state = NEW;
    return 1;
}
u32 MPGetTaskQInfo(const Queue *q, b32 *to) { return to[0] = q->state, to[1] = q->tasks, to[2] = q->ready, to[3] = q->running, to[4] = q->unknown, to[5] = q->over, 1; }
u32 MPWaitTaskQWithTimeout(Queue *q, u32 states, u64 ns) {
    if (q->state & states) return g_now->late = false, 1;
    if (std::exchange(g_now->late, false)) return 0;
    return wait(ea(q), ns == ~0ull ? 0 : now() + ns * TICKS / 1000000000), 0;
}
u32 MPWaitTaskQ(Queue *q, u32 states) { return MPWaitTaskQWithTimeout(q, states, ~0ull); }
u32 MPGetTaskInfo(const Task *t, b32 *to) { return to[0] = t->state, to[1] = t->result, to[2] = t->core, to[3] = (u32)(t->took >> 32), to[4] = (u32)t->took, 1; }
u32 MPGetTaskUserData(const Task *t) { return t->user; }
void MPSetTaskUserData(Task *t, u32 v) { t->user = v; }

// Running them goes in the program's own code, between two functions of ours: one gives the next task there is, or none; the other's told that it's done
u32 begins(Task *t) {
    if (t->state != TASK_READY) return 0;
    if (Queue *const q = t->queue ? at<Queue>(t->queue) : nullptr) {
        if (q->state == STOPPING || q->state == STOPPED) return 0;
        q->ready -= 1, q->running += 1;
    }
    return t->state = TASK_RUNS, t->core = g_now->core, t->took = now(), 1;
}
u32 take(Queue *q) {
    const u32 t = MPDequeTask(q);
    return t && begins(at<Task>(t)) ? t : 0;
}
void did(Queue *q, Task *t, u32 result) {
    t->result = result, t->state = TASK_OVER, t->took = now() - t->took;
    q->running -= 1, q->over += 1;
    if (q->state == STOPPING && !q->running) now_is(q, STOPPED);
    if (q->over == q->tasks) now_is(q, OVER);
}
u32 ends(Task *t, u32 result) {
    if (t->queue) did(at<Queue>(t->queue), t, result); else t->result = result, t->state = TASK_OVER, t->took = now() - t->took;
    return 1;
}
}  // namespace
u32 assembled(const u32 *code, size_t N, std::initializer_list<u32> calls) {  // code of the program's kind, of ours (60000000 60000000: a call's address into r12)
    const u32 to = code_room(N);
    auto next = calls.begin();
    for (u32 k = 0; k < N; k++) *at<b32>(to + 4 * k) = code[k];
    for (u32 k = 0; k + 1 < N; k++) if (code[k] == 0x60000000 && code[k + 1] == 0x60000000) *at<b32>(to + 4 * k) = 0x3D800000 | *next >> 16, *at<b32>(to + 4 * ++k) = 0x618C0000 | (*next++ & 0xFFFF);
    return to;
}
namespace {
void MPRunTasksFromTaskQ(Cpu &c) {  // (queue, how many at a time: one by one it's the same)
    static constexpr u32 k_run[] = {
        0x7C0802A6, 0x90010004, 0x9421FFE8, 0x93E10010, 0x93C10014, 0x7C7F1B78,              // r31: the queue
        0x7FE3FB78, 0x60000000, 0x60000000, 0x7D8903A6, 0x4E800421, 0x7C7E1B79, 0x41820038,  // more: r30 = take(queue); none: out
        0x819E000C, 0x807E0010, 0x809E0014, 0x7D8903A6, 0x4E800421,                          // its function(a, b)
        0x7C651B78, 0x7FC4F378, 0x7FE3FB78, 0x60000000, 0x60000000, 0x7D8903A6, 0x4E800421,  // did(queue, r30, what it gave)
        0x4BFFFFB4, 0x38600001, 0x83E10010, 0x83C10014, 0x38210018, 0x80010004, 0x7C0803A6, 0x4E800020};
    static const u32 to = assembled(k_run, std::size(k_run), {stub_of(ours<take>, "a queue's next task"), stub_of(ours<did>, "a queue's task is over")});
    go_to(c, to);
}
void MPRunTask(Cpu &c) {
    static constexpr u32 k_run[] = {0x7C0802A6, 0x90010004, 0x9421FFE8, 0x93C10014, 0x7C7E1B78,              // r30: the task
                                    0x60000000, 0x60000000, 0x7D8903A6, 0x4E800421, 0x2C030000, 0x41820030,  // begins(task); it can't: out
                                    0x819E000C, 0x807E0010, 0x809E0014, 0x7D8903A6, 0x4E800421,              // its function(a, b)
                                    0x7C641B78, 0x7FC3F378, 0x60000000, 0x60000000, 0x7D8903A6, 0x4E800421,  // ends(task, what it gave)
                                    0x83C10014, 0x38210018, 0x80010004, 0x7C0803A6, 0x4E800020};
    static const u32 to = assembled(k_run, std::size(k_run), {stub_of(ours<begins>, "a task begins"), stub_of(ours<ends>, "a task ends")});
    go_to(c, to);
}

const Export k_list[] = {
    OURS(MPInitTaskQ), OURS(MPTermTaskQ), OURS(MPInitTask), OURS(MPTermTask), OURS(MPEnqueTask), OURS(MPDequeTasks), OURS(MPDequeTask), OURS(MPStartTaskQ), OURS(MPStopTaskQ),
    OURS(MPResetTaskQ), OURS(MPGetTaskQInfo), OURS(MPWaitTaskQWithTimeout), OURS(MPWaitTaskQ), OURS(MPGetTaskInfo), OURS(MPGetTaskUserData), OURS(MPSetTaskUserData),
    OURS(MPRunTasksFromTaskQ), OURS(MPRunTask),
};
const Joins joins("coreinit", k_list);
}  // namespace
