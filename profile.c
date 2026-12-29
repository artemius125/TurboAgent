#ifndef __APPLE__
#define _XOPEN_SOURCE 700
#endif
#include "agent.h"
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/types.h>
#include <sys/sysctl.h>
#endif

/* Single-threaded CLI. Rebuild only on explicit refresh, never write a file. */
static char snapshot[3072];
static void append(const char *fmt, ...)
{
    size_t n = strlen(snapshot);
    va_list ap;
    va_start(ap,fmt);
    vsnprintf(snapshot+n,sizeof snapshot-n,fmt,ap);
    va_end(ap);
}

/* Version queries must not run a project executable. Reject writable
   replacements, including through a symlink to a user-owned location. */
static int trusted_tree(char *path)
{
    struct stat s;
    char *slash;
    do {
        if (stat(path,&s) || s.st_uid != 0 || (s.st_mode & 0022)) return 0;
        slash = strrchr(path,'/');
        if (!slash || slash==path) break;
        *slash=0;
    } while (*path);
    return 1;
}

static int trusted(const char *file)
{
    char path[PATH_MAX];
    struct stat s;
    if (*file!='/' || strlen(file)>=sizeof path || stat(file,&s) ||
        !S_ISREG(s.st_mode) || access(file,X_OK)) return 0;
    strcpy(path,file);
    return trusted_tree(path) && realpath(file,path) && trusted_tree(path);
}

/* Only the numeric version is included, never arbitrary command output.
   Keep the environment free of shell startup files, project search paths,
   configuration, credentials and locale-specific version formatting. */
static void version(const char *file, const char *opt, const char *opt2,
                    char out[32])
{
    const char *argv[]={"/usr/bin/env","-i","PATH=/usr/bin:/bin","LC_ALL=C",
                        "HOME=/var/empty",file,opt,opt2,NULL};
    int status;
    char *raw;
    *out=0;
    if (!trusted(file) || !trusted(argv[0])) return;
    raw=process(argv,NULL,1,4096,&status);
    if (raw && !status) {
        char *p=strpbrk(raw,"0123456789");
        if (p) {
            size_t n=strspn(p,"0123456789.");
            if (n>0 && n<32) { memcpy(out,p,n); out[n]=0; }
        }
    }
    free(raw);
}

static int tool(const char *path, const char *opt, const char *opt2)
{
    char v[32]="";
    struct stat st;
    if (stat(path,&st) || !S_ISREG(st.st_mode) || access(path,X_OK)) return 0;
    if (opt) version(path,opt,opt2,v);
    append(" %s%s%s",path,*v?" ":"",v);
    return 1;
}

static void hardware(void)
{
    char cpu[192]="";
    unsigned long long bytes=0;
    char *p;
#ifdef __APPLE__
    size_t len=sizeof cpu-1;
    if (sysctlbyname("machdep.cpu.brand_string",cpu,&len,NULL,0)) *cpu=0;
    len=sizeof bytes;
    if (sysctlbyname("hw.memsize",&bytes,&len,NULL,0)) bytes=0;
#else
    FILE *f=fopen("/proc/cpuinfo","r");
    long pages=sysconf(_SC_PHYS_PAGES), size=sysconf(_SC_PAGESIZE);
    if (pages>0 && size>0) bytes=(unsigned long long)pages*size;
    if (f) {
        char line[256];
        while (fgets(line,sizeof line,f)) {
            if (!strncmp(line,"model name",10) && (p=strchr(line,':'))) {
                strncpy(cpu,p+1,sizeof cpu-1);
                break;
            }
        }
        fclose(f);
    }
#endif
    p=cpu;
    while (*p==' ') p++;
    if (*p) {
        int space=0;
        append(", ");
        for (;*p && *p!='\n';p++) {
            if (*p==' ' || *p=='\t') space=1;
            else if (*p>32 && *p<127) { append("%s%c",space?" ":"",*p); space=0; }
        }
    }
    if (bytes) append(", %llu MiB RAM",bytes/(1024*1024));
}

char *machine_profile(int refresh)
{
    struct utsname u;
    if (!refresh && *snapshot) return strdup(snapshot);
    *snapshot=0;
    if (uname(&u)) memset(&u,0,sizeof u);
#ifdef __APPLE__
    {
        char v[32];
        version("/usr/bin/sw_vers","-productVersion",NULL,v);
        append("Mac OS X %s%s (Darwin %s), %s",v,
               !strncmp(v,"10.6.",5)?" Snow Leopard":"",u.release,u.machine);
    }
#else
    append("%s %s, %s",u.sysname,u.release,u.machine);
#endif
#ifdef __APPLE__
    append(" kernel, %s process",sizeof(void*)==8?"x86_64":"i386");
#endif
    hardware();
    append("\nSystem:");
    tool("/bin/bash","--version",NULL);
    tool("/usr/bin/make","--version",NULL);
#ifdef __APPLE__
    tool("/usr/bin/clang","--version",NULL);
#ifdef __clang__
    append(" (built with clang %s)",__clang_version__);
#endif
    tool("/usr/bin/python","-S","-V");
    tool("/usr/bin/curl","-q","--version");
    tool("/usr/bin/osascript",NULL,NULL);
    append("\nMacPorts (detected executables):");
    tool("/opt/local/bin/port",NULL,NULL);
    tool("/opt/local/bin/curl","-q","--version");
    tool("/opt/local/bin/git","--version",NULL);
    tool("/opt/local/bin/ssh","-V",NULL);
    tool("/opt/local/bin/sftp",NULL,NULL);
    if (!tool("/opt/local/bin/python3.12","-S","-V"))
        tool("/opt/local/bin/python3","-S","-V");
    tool("/opt/local/bin/rg",NULL,NULL);
    append("\nPrefer the detected MacPorts paths for HTTPS, SSH, Git and Python 3. "
           "Use BSD utility syntax and /bin/bash compatible scripts. Avoid GNU-only flags, "
           "Bash 4 features, modern SDK calls and system Python for Python 3 code. "
           "Use port installed to check missing packages. Ask before installing or upgrading.");
#else
    tool("/usr/bin/cc","--version",NULL);
    tool("/usr/bin/python3","-S","-V");
    tool("/usr/bin/curl","-q","--version");
    tool("/usr/bin/git","--version",NULL);
#endif
    append("\nUse this session snapshot directly. Recheck only missing or changed facts.");
    return strdup(snapshot);
}
