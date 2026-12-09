#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <unistd.h>

#define MAXTHREAD 10
#define REQUEST 1
#define REPLY 2

struct msg {
    int type; /* REQUEST or REPLY */
    int iFrom; /* who sent the message (0 ... number-of-threads) */
    int value; /* the value of the message; -1 means terminate */
    int cnt; /* count of operations (used in REPLY) */
    int tot; /* total value in seconds (used in REPLY) */
};

/* Each mailbox holds one message and two semaphores:
 *   psem - producer waits here if mailbox is full  (init=1)
 *   csem  - consumer waits here if mailbox is empty (init=0)
 */
typedef struct {
    struct msg message;
    sem_t psem;   /* 1 = space available for sender   */
    sem_t csem;    /* 1 = message available for receiver */
} Mailbox;

/* Multi-slot reply box for mailbox 0.
 * Holds up to MAXTHREAD replies so every worker can SendMsg(0,...)
 * without ever blocking, regardless of when thread 0 reads them.
 */
typedef struct {
    struct msg slots[MAXTHREAD];
    int head, tail, count;
    pthread_mutex_t lock;
    sem_t available;  /* counts deposited-but-unread replies */
} ReplyBox;


/* retry-queue (singly-linked list) */
struct qnode {
    struct msg m;
    struct qnode *next;
};
struct queue {
    struct qnode *head;
    struct qnode *tail;
};

/* globals */
static Mailbox mailboxes[MAXTHREAD];
static ReplyBox rbox;
static pthread_t tids[MAXTHREAD];
static int numThreads;

/* queue helpers */
static void enqueue(struct queue *q, const struct msg *m) {
    struct qnode *n = malloc(sizeof *n);
    if (!n) { perror("malloc"); exit(1); }
    n->m = *m;  n->next = NULL;
    if (q->tail) q->tail->next = n; else q->head = n;
    q->tail = n;
}

static struct msg *peek(struct queue *q)  { return q->head ? &q->head->m : NULL; }

static void dequeue(struct queue *q) {
    struct qnode *old = q->head;
    q->head = old->next;
    if (!q->head) q->tail = NULL;
    free(old);
}

static int qempty(const struct queue *q) { return q->head == NULL; }

void InitMailBox(int n) {
    for (int i = 0; i <= n; i++) {

        /* starts empty */
        if (sem_init(&mailboxes[i].psem, 0, 1) < 0) { perror("sem_init"); exit(1); }

        /* nothing to read */
        if (sem_init(&mailboxes[i].csem, 0, 0) < 0) { perror("sem_init"); exit(1); }
    }
    /* Reply box 0: circular buffer, holds up to MAXTHREAD messages */
    rbox.head = rbox.tail = rbox.count = 0;
    pthread_mutex_init(&rbox.lock, NULL);
    sem_init(&rbox.available, 0, 0);
}

/* SendMsg to a worker mailbox (1..N) — blocking */
void SendMsgWorker(int iTo, struct msg *pMsg) {
    sem_wait(&mailboxes[iTo].psem);
    mailboxes[iTo].message = *pMsg;
    sem_post(&mailboxes[iTo].csem);
}

/* SendMsg to mailbox 0 (reply box) — never blocks, circular buffer */
void SendMsgReply(struct msg *pMsg) {
    pthread_mutex_lock(&rbox.lock);
    rbox.slots[rbox.tail] = *pMsg;
    rbox.tail = (rbox.tail + 1) % MAXTHREAD;
    rbox.count++;
    pthread_mutex_unlock(&rbox.lock);
    sem_post(&rbox.available);
}

/* Public SendMsg: routes to the right implementation */
void SendMsg(int iTo, struct msg *pMsg) {
    if (iTo == 0) { SendMsgReply(pMsg); }
    else { SendMsgWorker(iTo, pMsg); }
}

void RecvMsg(int iRecv, struct msg *pMsg) {
    (void)iRecv;  /* always mailbox 0 for thread 0 */
    sem_wait(&rbox.available);
    pthread_mutex_lock(&rbox.lock);
    *pMsg = rbox.slots[rbox.head];
    rbox.head = (rbox.head + 1) % MAXTHREAD;
    rbox.count--;
    pthread_mutex_unlock(&rbox.lock);
}

/* RecvMsg for workers: blocks until a message arrives in their slot */
void RecvMsgWorker(int iRecv, struct msg *pMsg) {
    sem_wait(&mailboxes[iRecv].csem);    /* block if mailbox is empty */
    *pMsg = mailboxes[iRecv].message;   /* read message              */
    sem_post(&mailboxes[iRecv].psem);  /* signal waiting sender     */
}


/* NBSendMsg – non-blocking send.
 * Returns  0 on success, -1 if the mailbox was already full.
 * Uses sem_trywait() which returns immediately (EAGAIN) if count == 0.
 */
int NBSendMsg(int iTo, struct msg *pMsg) {
    if (sem_trywait(&mailboxes[iTo].psem) != 0)
        return -1;              /* mailbox full – not delivered */
    mailboxes[iTo].message = *pMsg;
    sem_post(&mailboxes[iTo].csem);
    return 0;
}

void *adder(void *arg) {
    int myId = (int)(long)arg;
    int sum = 0;
    int count = 0;
    time_t start = time(NULL);   /* record creation time */
    struct msg m;

    while (1) {
        RecvMsgWorker(myId, &m);

        if (m.value < 0) {
            /* Termination message – send reply and exit */
            struct msg reply;
            reply.type = REPLY;
            reply.iFrom = myId;
            reply.value = sum;
            reply.cnt = count;
            reply.tot = (int)(time(NULL) - start);
            SendMsg(0, &reply);
            return NULL;
        }

        /* Normal REQUEST – accumulate and sleep */
        sum += m.value;
        count += 1;
        sleep(1);
    }
}

int readValidateLine(int *value, int *tidx) {
    /* read input loop */
    char line[256];
    while (fgets(line, sizeof(line), stdin) != NULL) {

        /* Require exactly two integers on the line */
        if (sscanf(line, "%d %d", value, tidx) != 2) {
            /* Not two integers – treat as EOF */
            return 0;
        }

        /* Validate value */
        if (*value < 0) {
            fprintf(stderr,
                    "Error: negative value %d on input line – skipping.\n", *value);
            continue;
        }

        /* Validate thread index */
        if (*tidx < 1 || *tidx > numThreads) {
            fprintf(stderr,
                    "Error: thread index %d is out of range [1..%d] – skipping.\n",
                    *tidx, numThreads);
            continue;
        }
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <num_threads> [nb]\n", argv[0]);
        return 1;
    }

    numThreads = atoi(argv[1]);
    if (numThreads < 1 || numThreads >= MAXTHREAD) {
        fprintf(stderr, "Error: num_threads must be 1..%d\n", MAXTHREAD - 1);
        return 1;
    }

    int nbMode = (argc >= 3 && strcmp(argv[2], "nb") == 0);

    /* Set up mailboxes BEFORE creating threads */
    InitMailBox(numThreads);

    /* Create worker threads 1 .. numThreads */
    for (int i = 1; i <= numThreads; i++) {
        if (pthread_create(&tids[i], NULL, adder, (void *)(long)i) != 0) {
            perror("pthread_create");
            return 1;
        }
    }

    if (nbMode) {
        struct queue retryQ[MAXTHREAD];
        int termSent[MAXTHREAD];

        for (int i = 0; i <= numThreads; i++) {
            retryQ[i].head = retryQ[i].tail = NULL;
            termSent[i] = 0;
        }

        /* Phase 1 – read all input, attempt delivery, queue failures */
        int value, tidx;
        while (readValidateLine(&value, &tidx)) {
            struct msg req = { REQUEST, 0, value, 0, 0 };
            if (NBSendMsg(tidx, &req) != 0)
                enqueue(&retryQ[tidx], &req);   /* mailbox full – retry later */
        }

        /* Phase 2 – drain retry queues and deliver terminations via NBSendMsg.
        *
        * For each thread on every spin:
        *   (a) queue non-empty  → try NBSendMsg for the head; dequeue on success.
        *   (b) queue empty, no term yet → try NBSendMsg the termination;
        *                                  mark termSent on success.
        * Loop until all terminations are confirmed delivered.
        */
        int pendingTerms = numThreads;

        while (pendingTerms > 0) {
            for (int i = 1; i <= numThreads; i++) {
                if (termSent[i]) continue;

                if (!qempty(&retryQ[i])) {
                    /* Still have data messages ahead of the termination */
                    if (NBSendMsg(i, peek(&retryQ[i])) == 0)
                        dequeue(&retryQ[i]);
                } else {
                    /* All data delivered – send termination */
                    struct msg term = { REQUEST, 0, -1, 0, 0 };
                    if (NBSendMsg(i, &term) == 0) {
                        termSent[i] = 1;
                        pendingTerms--;
                    }
                }
            }
        }

        /* Phase 3 – collect one REPLY per thread */
        for (int i = 0; i < numThreads; i++) {
            struct msg reply;
            RecvMsg(0, &reply);
            printf("The result from thread %d is %d from %d operations during %d secs.\n",
                reply.iFrom, reply.value, reply.cnt, reply.tot);
        }

        /* Clean up any leftover nodes (should be none) */
        for (int i = 1; i <= numThreads; i++)
            while (!qempty(&retryQ[i])) dequeue(&retryQ[i]);
    } else {
        int value, tidx;
        while (readValidateLine(&value, &tidx)) {
            struct msg req = { REQUEST, 0, value, 0, 0 };
            SendMsg(tidx, &req);
        }
        /* Send termination to every worker */
        for (int i = 1; i <= numThreads; i++) {
            struct msg term = { REQUEST, 0, -1, 0, 0 };
            SendMsg(i, &term);
        }
        /* Collect replies */
        for (int i = 0; i < numThreads; i++) {
            struct msg reply;
            RecvMsg(0, &reply);
            printf("The result from thread %d is %d from %d operations during %d secs.\n",
                reply.iFrom, reply.value, reply.cnt, reply.tot);
        }
    }

    /* join all worker threads */
    for (int i = 1; i <= numThreads; i++)
        pthread_join(tids[i], NULL);

    /* destroy semaphores */
    for (int i = 0; i <= numThreads; i++) {
        sem_destroy(&mailboxes[i].psem);
        sem_destroy(&mailboxes[i].csem);
    }
    /* Destroy reply box */
    sem_destroy(&rbox.available);
    pthread_mutex_destroy(&rbox.lock);

    return 0;
}