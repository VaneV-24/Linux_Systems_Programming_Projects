/* Observations compared to regular Linux shells:
 * - This shell lacks advanced features like piping, redirection, wildcards
 * - No command history or tab completion
 * - Limited error handling for malformed input
 * - Background job control is basic (no job suspension/resumption)
 * - No environment variable expansion beyond prompt
 * - Signal handling is minimal (doesn't handle SIGCHLD properly)
 * - Job numbering resets when jobs complete (real shells maintain unique IDs)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/resource.h>

#define MAXLINE 128
#define MAXARGS 32
#define DEFAULT_PROMPT "==>"

typedef struct {
    pid_t pid;
    char command[MAXLINE];
} BackgroundJob;

BackgroundJob bGJobs[MAXARGS];
int bGJobsCount = 0;

void addBGJob(pid_t pid, char **args) {
    int i;
    bGJobs[bGJobsCount].pid = pid;
    bGJobs[bGJobsCount].command[0] = '\0';
    
    for (i = 0; args[i] != NULL && i < MAXARGS; i++) {
        strcat(bGJobs[bGJobsCount].command, args[i]);
        if (args[i+1] != NULL) {
            strcat(bGJobs[bGJobsCount].command, " ");
        }
    }
    
    bGJobsCount++;
}

void removeBGJob(pid_t pid) {
    int i, j;
    for (i = 0; i < bGJobsCount; i++) {
        if (bGJobs[i].pid == pid) {
            // Shift remaining jobs down
            for (j = i; j < bGJobsCount - 1; j++) {
                bGJobs[j] = bGJobs[j+1];
            } 
            bGJobsCount--;
            return;
        }
    }
}

int findJobNum(pid_t pid) {
    int i;
    for (i = 0; i < bGJobsCount; i++) {
        if (bGJobs[i].pid == pid) {
            return i + 1;  // Job numbers start at 1
        }
    }
    return 1;  // Fallback
}

void checkBGJobs(int wait_all) {
    int status;
    struct rusage usage;
    pid_t pid;
    int options = wait_all ? 0 : WNOHANG;
    
    while ((pid = wait4(-1, &status, options, &usage)) > 0) {
        int job_num = findJobNum(pid);
        printf("[%d] %d Completed\n", job_num, pid);
        
        // Print statistics for the background job
        long user_ms = usage.ru_utime.tv_sec * 1000 + usage.ru_utime.tv_usec / 1000;
        long sys_ms = usage.ru_stime.tv_sec * 1000 + usage.ru_stime.tv_usec / 1000;
        
        printf("User time: %ld ms\n", user_ms);
        printf("System time: %ld ms\n", sys_ms);
        printf("Involuntary context switches: %ld\n", usage.ru_nivcsw);
        printf("Voluntary context switches: %ld\n", usage.ru_nvcsw);
        printf("Major page faults: %ld\n", usage.ru_majflt);
        printf("Minor page faults: %ld\n", usage.ru_minflt);
        printf("Maximum resident set size: %ld KB\n", usage.ru_maxrss);
        
        removeBGJob(pid);
    }
}

void listJobs(void) {
    int i;
    for (i = 0; i < bGJobsCount; i++) {
        printf("[%d] %d %s\n", i+1, bGJobs[i].pid, bGJobs[i].command);
    }
}

void executeCommandWithStatistics(char* cmd, char **args, int background) {
    int pid = fork();
    int status;
    struct rusage usage;
    struct timeval startTime, endTime;

    if (pid < 0) {
        perror("fork failed");
        return;
    } else if (pid == 0) {
        execvp(cmd, args);
        perror(cmd);
        exit(1);
    } else {

        if (background) {
            // Background job - don't wait, just track it
            printf("[%d] %d\n", bGJobsCount + 1, pid);
            addBGJob(pid, args);
            return;  // Return immediately to prompt
        }

        gettimeofday(&startTime, NULL);

        pid_t waited_pid;
        while ((waited_pid = wait4(-1, &status, 0, &usage)) != pid) {
            if (waited_pid > 0) {
                int job_num = findJobNum(waited_pid);
                printf("[%d] %d Completed\n", job_num, waited_pid);
                
                // Print statistics for the background job
                long user_ms = usage.ru_utime.tv_sec * 1000 + usage.ru_utime.tv_usec / 1000;
                long sys_ms = usage.ru_stime.tv_sec * 1000 + usage.ru_stime.tv_usec / 1000;
                
                printf("User time: %ld ms\n", user_ms);
                printf("System time: %ld ms\n", sys_ms);
                printf("Involuntary context switches: %ld\n", usage.ru_nivcsw);
                printf("Voluntary context switches: %ld\n", usage.ru_nvcsw);
                printf("Major page faults: %ld\n", usage.ru_majflt);
                printf("Minor page faults: %ld\n", usage.ru_minflt);
                printf("Maximum resident set size: %ld KB\n", usage.ru_maxrss);
                
                removeBGJob(waited_pid);
            } else if (waited_pid < 0) {
                perror("wait4 failed");
                return;
            }
        }

        gettimeofday(&endTime, NULL);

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
}



int main(int argc, char *argv[]) {

    if (argc >= 2) {
        executeCommandWithStatistics(argv[1], &argv[1], 0);
        return 0;
    }

    char prompt[MAXLINE];
    char line[MAXLINE];
    strcpy(prompt, DEFAULT_PROMPT);

    while (1) {
        printf("%s ", prompt); // print the prompt
        fflush(stdout);
        if (fgets(line, MAXLINE, stdin) == NULL) { printf("\n"); break; } // get the line

        // remove newline character
        line[strcspn(line, "\n")] = 0;

        if (strlen(line) == 0) continue; // ignore empty lines

        // tokenize input
        char *args[MAXARGS];
        char *token = strtok(line, " \t");
        int i = 0;

        while (token != NULL && i < MAXARGS - 1) { // gets all the tokens, no more than MAXARGS
            args[i++] = token; // add them to args
            token = strtok(NULL, " \t");
        }
        args[i] = NULL; // add the final null

        if (args[0] == NULL) continue; // avoid crash if only whitespace entered

        int background = 0;
        if (i > 0 && strcmp(args[i-1], "&") == 0) {
            background = 1;
            args[i-1] = NULL;  // Remove '&' from arguments
        }

        char *cmd = args[0]; // set cmd to the command

        // exit
        if (strcmp(cmd, "exit") == 0) {
            if (bGJobsCount > 0) {
                printf("There are background jobs still running.\n");
                checkBGJobs(1);
            }
            break;
        }
        // cd
        else if (strcmp(cmd, "cd") == 0) {
            if (args[1]) {
                if (chdir(args[1]) != 0) perror("cd failed");
            } else {
                fprintf(stderr, "cd: missing argument\n");
            }
        }

        // set prompt = newprompt
        else if (strcmp(cmd, "set") == 0) {
            if (args[1] && strcmp(args[1], "prompt") == 0 &&
                args[2] && strcmp(args[2], "=") == 0 &&
                args[3]) {
                strcpy(prompt, args[3]);
            } else {
                fprintf(stderr, "Usage: set prompt = newprompt\n");
            }
        } else if (strcmp(cmd, "jobs") == 0) {
            listJobs();
        }

        // other command
        else {
            executeCommandWithStatistics(cmd, args, background);
        }
    }
    return 0;
}