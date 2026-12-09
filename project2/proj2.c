#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <fcntl.h>
#define BUFSIZE 1024
#define MAX_CHUNK_SIZE 8192
#define MAX_PROCESSES 16

void printResourceUsage(struct timeval startTime, struct timeval endTime) {
    struct rusage usage;
    
    // Get resource usage for this process
    getrusage(RUSAGE_SELF, &usage);

    long wallSeconds =
            (endTime.tv_sec - startTime.tv_sec) * 1000 +
            (endTime.tv_usec - startTime.tv_usec) / 1000;

    long user_ms = usage.ru_utime.tv_sec * 1000 + usage.ru_utime.tv_usec / 1000;
    long sys_ms = usage.ru_stime.tv_sec * 1000 + usage.ru_stime.tv_usec / 1000;
        
    printf("\nUser time: %ld ms\n", user_ms);
    printf("System time: %ld ms\n", sys_ms);
    printf("Elapsed time: %ld ms\n", wallSeconds);
    printf("Involuntary context switches: %ld\n", usage.ru_nivcsw);
    printf("Voluntary context switches: %ld\n", usage.ru_nvcsw);
    printf("Major page faults: %ld\n", usage.ru_majflt);
    printf("Minor page faults: %ld\n", usage.ru_minflt);
    printf("Maximum resident set size: %ld KB\n", usage.ru_maxrss);
}

void callMmap(char *filename, char searchchar, int numProcesses) {
    int fd;
    char *pchFile;
    struct stat sb;
    off_t i;
    int count = 0;
    
    /* Map the input file into memory */
    if ((fd = open (filename, O_RDONLY)) < 0) {
	    perror("Could not open file");
	    exit (1);
    }

    if(fstat(fd, &sb) < 0){
	    perror("Could not stat file to obtain its size");
	    exit(1);
    }

    if ((pchFile = (char *) mmap (NULL, sb.st_size, PROT_READ, MAP_SHARED, fd, 0)) 
	== (char *) -1)	{
	    perror("Could not mmap file");
	    exit (1);
    }

    if (numProcesses <= 1) {
        // Process the file contents - search for character
        for (i = 0; i < sb.st_size; i++) {
            if (pchFile[i] == searchchar) {
                count++;
            }
        }
        printf("Number of occurrences of '%c': %d\n", searchchar, count);
    } else {
        // Parallel processing with multiple processes
        pid_t pid;
        int proc;
        // Calculate chunk size for each process
        off_t chunkSize = sb.st_size / numProcesses;

        // Create child processes
        for (proc = 0; proc < numProcesses; proc++) {
            pid = fork();

            if (pid < 0) {
                perror("Fork failed");
                exit(1);
            } else if (pid == 0) {
                // Child process
                off_t start = proc * chunkSize;
                off_t end = (proc == numProcesses - 1) ? sb.st_size : (proc + 1) * chunkSize;
                int childCount = 0;
                off_t j;

                //Search for character in assigned chunk
                for (j = start; j < end; j++) {
                    if (pchFile[j] == searchchar) {
                        childCount++;
                    }
                }
                printf("(Process %d) Number of occurrences of '%c': %d\n", proc, searchchar, childCount);

                //Clean up and exit child process
                munmap(pchFile, sb.st_size);
                close(fd);
                exit(0);
            }
        }

        // Parent process waits for all children to finish
        for (proc = 0; proc < numProcesses; proc++) {
            wait(NULL);
        }
    }

    //Clean up
    if(munmap(pchFile, sb.st_size) < 0){
	    perror("Could not unmap memory");
	    exit(1);
    }

    close(fd);
}

void readInChunks(char *filename, char searchchar, int chunkSize) {
    int fd, i, bytesRead;
    char *buf = (char *) malloc(chunkSize);
    int count = 0;

    if ((fd = open (filename, O_RDONLY)) < 0) {
    perror("Could not open file");
    exit (1);
    }

    if (buf == NULL) {
        perror("Could not allocate buffer");
        exit(1);
    }

    // Read the file in chunks
    while ((bytesRead = read(fd, buf, chunkSize)) > 0) {
        for (i = 0; i < bytesRead; i++) {
            if (buf[i] == searchchar) {
                count++;
            }
        }
    }

    if (bytesRead < 0) {
        perror("Error reading file");
        exit(1);
    }

    printf("Number of occurrences of '%c': %d\n", searchchar, count);

    free(buf);
    close(fd);
}

int main(int argc, char *argv[]) {
    char searchchar;
    int chunkSize = BUFSIZE;
    struct timeval startTime, endTime;

    // Get the search character
    searchchar = argv[2][0];

    // Start timing
    gettimeofday(&startTime, NULL);

    // Check for optional third argument
    if (argc >= 4) {
        if (strcmp(argv[3], "mmap") == 0) {
            // Use memory-mapped I/O with default single process
            callMmap(argv[1], searchchar, 1);
        } else if (argv[3][0] == 'p' || argv[3][0] == 'P') {
            // Use memory-mapped I/O with mulltiple processes
            int numProcesses = atoi(&argv[3][1]);

            if (numProcesses <= 0) {
                fprintf(stderr, "Invalid number of processes: %s\n", argv[3]);
                exit(1);
            }

            if (numProcesses > MAX_PROCESSES) {
                fprintf(stderr, "Number of processes exceeds maximum limit of %d\n", 
                        MAX_PROCESSES);
                exit(1);
            }

            callMmap(argv[1], searchchar, numProcesses);
    } else {
            // Try to parse as chunk size
            chunkSize = atoi(argv[3]);
            if (chunkSize <= 0) {
                fprintf(stderr, "Invalid chunk size: %s\n", argv[3]);
                exit(1);
            }
            // Enforce maximum chunk size limit
            if (chunkSize > MAX_CHUNK_SIZE) {
                fprintf(stderr, "Chunk size exceeds maximum limit of %d bytes\n", 
                        MAX_CHUNK_SIZE);
                exit(1);
            }
            // Use read() with custom chunk size
            fprintf(stderr, "file open\n");
            readInChunks(argv[1], searchchar, chunkSize);
        }
    } else {
        fprintf(stderr, "file open\n");
        // No third argument - use default read() with BUFSIZE
        readInChunks(argv[1], searchchar, chunkSize);
    }

    // End timing and print statistics
    gettimeofday(&endTime, NULL);
    printResourceUsage(startTime, endTime);

    return 0;
}