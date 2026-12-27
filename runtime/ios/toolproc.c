// platform.h's child processes on a phone. runtime/gamebuild.c starts three kinds of program: the recompiler, the C compiler
// and the linker. An iPhone app can't start any, so each is a call into OdysseyBuilder.framework (ios/builder/builder.h) on a
// thread of its own, and waiting for it, its exit code and its log work as for a process. What can't be done to a thread is
// ending it from outside: a killed one is left to finish and its result is dropped.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../paths.h"
#include "../platform.h"
#include "ios_app.h"

#ifdef RT_IOS
static struct {
    void (*init)(const char *home);
    const char *(*version)(void);
    int (*clang)(int, const char *const *, const char *);
    int (*link)(int, const char *const *, const char *);
    int (*generate)(int, const char *const *, const char *);
} odb;
static char g_error[256];

static bool framework_path(char *out, size_t n) { return rt_resource("Frameworks/OdysseyBuilder.framework/OdysseyBuilder", NULL, out, n); }
bool ios_builder_there(void) {
    char p[1100], h[1100];
    return framework_path(p, sizeof p) && rt_resource("builder", NULL, h, sizeof h);
}
void ios_builder_error(char *out, size_t size) { snprintf(out, size, "%s", g_error); }

static bool builder(void) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int state;  // 1 there, -1 not
    pthread_mutex_lock(&lock);
    if (!state) {
        char p[1100], h[1100];
        state = -1;
        void *lib = framework_path(p, sizeof p) && rt_resource("builder", NULL, h, sizeof h) ? dlopen(p, RTLD_NOW | RTLD_LOCAL) : NULL;
        if (!lib) {
            const char *e = dlerror();
            snprintf(g_error, sizeof g_error, "%s", e ? e : "OdysseyBuilder.framework isn't in this copy of the app");
            fprintf(stderr, "[builder] %s\n", g_error);
        } else {
            odb.init = (void (*)(const char *))dlsym(lib, "odb_init");
            odb.version = (const char *(*)(void))dlsym(lib, "odb_version");
            odb.clang = (int (*)(int, const char *const *, const char *))dlsym(lib, "odb_clang");
            odb.link = (int (*)(int, const char *const *, const char *))dlsym(lib, "odb_link");
            odb.generate = (int (*)(int, const char *const *, const char *))dlsym(lib, "odb_generate");
            if (odb.init && odb.version && odb.clang && odb.link && odb.generate) {
                odb.init(h);
                state = 1;
                fprintf(stderr, "[builder] %s\n", odb.version());
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return state > 0;
}

typedef struct {
    char **argv, *log;
    int argc, code;
    volatile bool done, dropped;
    pthread_mutex_t lock;
    pthread_cond_t cond;
} Job;

static void job_free(Job *j) {
    for (int i = 0; i < j->argc; i++) free(j->argv[i]);
    free(j->argv);
    free(j->log);
    pthread_mutex_destroy(&j->lock);
    pthread_cond_destroy(&j->cond);
    free(j);
}

static void *job_main(void *arg) {
    Job *j = arg;
    const char *name = strrchr(j->argv[0], '/');
    name = name ? name + 1 : j->argv[0];
    const char *const *av = (const char *const *)j->argv;
    int code = 127;
    pthread_setname_np(name);
    if (!builder()) code = 126;
    else if (!strcmp(name, "odysseygen")) code = odb.generate(j->argc, av, j->log);
    else if (j->argc == 2 && !strcmp(j->argv[1], "version")) {
        FILE *f = fopen(j->log ? j->log : "/dev/null", "w");
        if (f) fprintf(f, "%s\n", odb.version()), fclose(f), code = 0;
    } else {
        bool compile = false;
        for (int i = 1; i < j->argc; i++) compile |= !strcmp(j->argv[i], "-c");
        code = compile ? odb.clang(j->argc, av, j->log) : odb.link(j->argc, av, j->log);
    }
    pthread_mutex_lock(&j->lock);
    j->code = code;
    j->done = true;
    bool dropped = j->dropped;
    pthread_cond_signal(&j->cond);
    pthread_mutex_unlock(&j->lock);
    if (dropped) job_free(j);
    return NULL;
}

PlatProc plat_spawn(const char *const argv[], const char *log_path, bool append_log) {
    (void)append_log;
    Job *j = calloc(1, sizeof *j);
    if (!j) return 0;
    while (argv[j->argc]) j->argc++;
    j->argv = calloc((size_t)j->argc + 1, sizeof *j->argv);
    for (int i = 0; i < j->argc; i++) j->argv[i] = strdup(argv[i]);
    j->log = log_path ? strdup(log_path) : NULL;
    pthread_mutex_init(&j->lock, NULL);
    pthread_cond_init(&j->cond, NULL);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 64u << 20);  // (clang on one 15,000-line function: far deeper than a thread's usual 512 KB)
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_USER_INITIATED, 0);
    pthread_t t;
    int err = pthread_create(&t, &at, job_main, j);
    pthread_attr_destroy(&at);
    if (err) { job_free(j); return 0; }
    return (PlatProc)j;
}

int plat_proc_wait(PlatProc p, bool block) {
    Job *j = (Job *)p;
    pthread_mutex_lock(&j->lock);
    while (block && !j->done) pthread_cond_wait(&j->cond, &j->lock);
    int r = j->done ? j->code : -1;
    pthread_mutex_unlock(&j->lock);
    if (r >= 0) job_free(j);
    return r;
}

void plat_proc_kill(PlatProc p) {
    Job *j = (Job *)p;
    pthread_mutex_lock(&j->lock);
    bool done = j->done;
    j->dropped = true;
    pthread_mutex_unlock(&j->lock);
    if (done) job_free(j);
}
#endif
