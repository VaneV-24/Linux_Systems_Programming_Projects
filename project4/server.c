#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>
#include <ctype.h>
#include <pthread.h>

#define MAX_LINE 4096
#define BUFFER_SIZE 4096
#define MAX_THREADS 15

/* shared stats */
int badFiles = 0;
int directories = 0;
int regularFiles = 0;
int specialFiles = 0;
int regularBytes = 0;
int textFiles = 0;
int textBytes = 0;

/* Mutex to protect all stat counters */
pthread_mutex_t statLock = PTHREAD_MUTEX_INITIALIZER;

/* Check if a regular file contains only text (printable + whitespace bytes) */
int isTextFile(const char *filename) {
    int fd = open(filename, O_RDONLY);
    if (fd < 0) return 0;

    char buffer[BUFFER_SIZE];
    ssize_t bytesRead;
    int isText = 1;

    while ((bytesRead = read(fd, buffer, BUFFER_SIZE)) > 0) {
        ssize_t i;
        for (i = 0; i < bytesRead; i++) {
            unsigned char c = (unsigned char)buffer[i];
            if (!isprint(c) && !isspace(c)) {
                isText = 0;
                break;
            }
        }
        if (!isText) break;
    }

    /* If read() returned an error, don't count as text */
    if (bytesRead < 0) {
        isText = 0;
    }

    close(fd);
    return isText;
}

/* Core logic: stat a file and update global counters.
   Used by both serial path and worker threads. */
void processFile(const char *filename) {
    struct stat statBuf;

    if (stat(filename, &statBuf) != 0) {
        pthread_mutex_lock(&statLock);
        badFiles++;
        pthread_mutex_unlock(&statLock);
        return;
    }

    if (S_ISDIR(statBuf.st_mode)) {
        pthread_mutex_lock(&statLock);
        directories++;
        pthread_mutex_unlock(&statLock);

    } else if (S_ISREG(statBuf.st_mode)) {
        int text = isTextFile(filename);  /* do expensive I/O outside the lock */

        pthread_mutex_lock(&statLock);
        regularFiles++;
        regularBytes += statBuf.st_size;
        if (text) {
            textFiles++;
            textBytes += statBuf.st_size;
        }
        pthread_mutex_unlock(&statLock);

    } else {
        pthread_mutex_lock(&statLock);
        specialFiles++;
        pthread_mutex_unlock(&statLock);
    }
}

void *workerThread(void *arg) {
    char *filename = (char *)arg;
    processFile(filename);
    free(filename);   /* each thread owns its own copy */
    return NULL;
}

int main(int argc, char *argv[]) {
    int useThreads  = 0;
    int threadLimit = 1;

    /* Parse command-line arguments */
    if (argc >= 2 && strcmp(argv[1], "thread") == 0) {
        useThreads = 1;
        if (argc >= 3) {
            threadLimit = atoi(argv[2]);
            if (threadLimit < 1) threadLimit = 1;
            if (threadLimit > MAX_THREADS) threadLimit = MAX_THREADS;
        }
    }

    char filename[MAX_LINE];

    /* Serial architecture */
    if (!useThreads) {
        /* Read one filename per line until EOF */
        while (fgets(filename, MAX_LINE, stdin) != NULL) {
            /* Strip trailing newline */
            size_t len = strlen(filename);
            if (len > 0 && filename[len - 1] == '\n') {
                filename[--len] = '\0';
            }
            if (len == 0) continue; /* Skip empty lines */

            processFile(filename);
        }

        printf("Bad Files: %d\n", badFiles);
        printf("Directories: %d\n", directories);
        printf("Regular Files: %d\n", regularFiles);
        printf("Special Files: %d\n", specialFiles);
        printf("Regular File Bytes: %d\n", regularBytes);
        printf("Text Files: %d\n", textFiles);
        printf("Text File Bytes: %d\n", textBytes);

        return 0;
    }

    /* Multi-threaded architecture */

    /* Circular array to remember thread ids in creation order */
    pthread_t threadIds[MAX_THREADS];
    int activeThreads = 0;   /* number of threads currently running  */
    int head = 0;   /* index of the oldest (next to join)   */
    int tail = 0;   /* index where the next id will be stored */

    /* Read one filename per line until EOF */
    while (fgets(filename, MAX_LINE, stdin) != NULL) {
        /* Strip trailing newline */
        size_t len = strlen(filename);
        if (len > 0 && filename[len - 1] == '\n') {
            filename[len - 1] = '\0';
            len--;
        }
        if (len == 0) continue; /* Skip empty lines */

        /* If we are at the thread limit, wait for the oldest thread first */
        if (activeThreads == threadLimit) {
            pthread_join(threadIds[head], NULL);
            head = (head + 1) % MAX_THREADS;
            activeThreads--;
        }

        /* Allocate a unique buffer for this filename so the thread owns it */
        char *filenameCopy = malloc(len + 1);
        if (filenameCopy == NULL) {
            fprintf(stderr, "malloc failed\n");
            exit(1);
        }
        strcpy(filenameCopy, filename);

        if (pthread_create(&threadIds[tail], NULL, workerThread, filenameCopy) != 0) {
            fprintf(stderr, "pthread_create failed\n");
            free(filenameCopy);
            exit(1);
        }

        tail = (tail + 1) % MAX_THREADS;
        activeThreads++;
    }

    /* Wait for all threads to complete */
    while (activeThreads > 0) {
        pthread_join(threadIds[head], NULL);
        head = (head + 1) % MAX_THREADS;
        activeThreads--;
    }

    printf("Bad Files: %d\n", badFiles);
    printf("Directories: %d\n", directories);
    printf("Regular Files: %d\n", regularFiles);
    printf("Special Files: %d\n", specialFiles);
    printf("Regular File Bytes: %d\n", regularBytes);
    printf("Text Files: %d\n", textFiles);
    printf("Text File Bytes: %d\n", textBytes);

    return 0;
}