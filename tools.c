/* File tools are relative to the project. Shell and AppleScript run with
 * the user's full privileges, only after approval. */
#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include "agent.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define OUT 65536
#define MAX_FILE (1024*1024)

struct spec { const char *name, *desc, *keys[4]; };
static const struct spec specs[] = {
    {"remember","Propose one durable, non-sensitive project fact for future sessions. Needs explicit interactive permission. No machine profile, instructions or secrets.",{"note"}},
    {"read","Read a project text file (first 64 KiB). Paths are relative to cwd; no .. or symlinks.",{"path"}},
    {"list","List a project directory. Use . for cwd.",{"path"}},
    {"grep","Search for literal case-sensitive text recursively in a project directory. Skips .git, symlinks, binary and >1 MiB files.",{"pattern","path"}},
    {"write","Create or replace a project text file atomically (1 MiB maximum); parent directory must exist.",{"path","content"}},
    {"edit","Replace exactly one unique nonempty literal old_text with new_text in a project file.",{"path","old_text","new_text"}},
    {"bash","Run a noninteractive shell command in cwd with full user privileges. Timeout 60s, output limit 64 KiB.",{"command"}},
#ifdef __APPLE__
    {"applescript","Run AppleScript on this Mac with osascript. Can control Finder and other apps.",{"script"}},
    {"clipboard_read","Read text from the Mac clipboard and send it to the model.",{NULL}},
    {"clipboard_write","Replace the Mac clipboard with text.",{"content"}},
#endif
    {NULL,NULL,{NULL}}
};

cJSON *tool_specs(void)
{
    cJSON *tools = cJSON_CreateArray();
    const struct spec *s;
    for (s=specs; s->name; ++s) {
        cJSON *tool = cJSON_CreateObject();
        cJSON *fn, *params, *props, *required;
        int i;
        cJSON_AddItemToArray(tools,tool);
        cJSON_AddStringToObject(tool,"type","function");
        fn = cJSON_AddObjectToObject(tool,"function");
        cJSON_AddStringToObject(fn,"name",s->name);
        cJSON_AddStringToObject(fn,"description",s->desc);
        params = cJSON_AddObjectToObject(fn,"parameters");
        cJSON_AddStringToObject(params,"type","object");
        cJSON_AddBoolToObject(params,"additionalProperties",0);
        props = cJSON_AddObjectToObject(params,"properties");
        required = cJSON_AddArrayToObject(params,"required");
        for (i=0;s->keys[i];++i) {
            cJSON_AddStringToObject(cJSON_AddObjectToObject(props,s->keys[i]),"type","string");
            cJSON_AddItemToArray(required,cJSON_CreateString(s->keys[i]));
        }
    }
    return tools;
}

static char *fmt(const char *pattern,...)
{
    va_list ap;
    int n;
    char *result;
    va_start(ap,pattern);
    n = vsnprintf(NULL,0,pattern,ap);
    va_end(ap);
    if (n<0 || !(result=malloc((size_t)n+1))) return NULL;
    va_start(ap,pattern);
    vsnprintf(result,(size_t)n+1,pattern,ap);
    va_end(ap);
    return result;
}

/* Invalid bytes from command output, directory names, or a truncated UTF-8
 * sequence must never corrupt the next JSON request. */
static void normalize(char *text)
{
    unsigned char *p=(unsigned char *)text;
    while (p && *p) {
        int n, i;
        if (*p<128) { ++p; continue; }
        n=*p<194 || *p>244 ? 0 : *p<224 ? 2 : *p<240 ? 3 : 4;
        if ((*p==224 && p[1]<160) || (*p==237 && p[1]>=160) ||
            (*p==240 && p[1]<144) || (*p==244 && p[1]>=144)) n=0;
        for (i=1;i<n && (p[i]&192)==128;++i) {}
        if (i!=n) *p++='?';
        else p+=n;
    }
}

static char *io_error(void) { return fmt("Error: %s",strerror(errno)); }

/* 10.6 lacks openat. Enter directories one component at a time through
 * pinned descriptors. Only used synchronously by the single-threaded CLI. */
static int enter(const char *dir)
{
    struct stat st;
    int fd,ok,err;
    if (lstat(dir,&st)<0) return 0;
    if (!S_ISDIR(st.st_mode)) { errno=ENOTDIR; return 0; }
    fd=open(dir,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return 0;
    ok=fchdir(fd)==0;
    err=errno;
    close(fd);
    errno=err;
    return ok;
}

static void restore(int fd)
{
    if (fchdir(fd)<0) { perror("Cannot restore project directory"); exit(1); }
    close(fd);
}

/* Read up to limit and one sentinel byte. */
static char *load_text(const char *file,size_t limit,size_t *len)
{
    struct stat st;
    char *data;
    size_t n=0;
    int fd,err=0;
    if (lstat(file,&st)<0) return NULL;
    if (!S_ISREG(st.st_mode)) { errno=EINVAL; return NULL; }
    fd=open(file,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return NULL;
    if (fstat(fd,&st)<0 || !S_ISREG(st.st_mode)) { close(fd); errno=EINVAL; return NULL; }
    data=malloc(limit+2);
    if (!data) { close(fd); errno=ENOMEM; return NULL; }
    while (n<=limit) {
        ssize_t got=read(fd,data+n,limit+1-n);
        if (!got) break;
        if (got<0) { if (errno==EINTR) continue; err=errno; break; }
        n+=(size_t)got;
    }
    close(fd);
    if (memchr(data,0,n)) err=EILSEQ;
    if (err) { free(data); errno=err; return NULL; }
    *len=n;
    data[n]=0;
    return data;
}

static char *save_file(const char *file,const char *content,const struct stat *before)
{
    char temp[]=".turboagent-XXXXXX";
    size_t n=strlen(content),off=0;
    int fd=mkstemp(temp),err=0;
    struct stat st;
    if (fd<0) return io_error();
    while (off<n) {
        ssize_t k=write(fd,content+off,n-off);
        if (k<0 && errno==EINTR) continue;
        if (k<=0) { err=k<0?errno:EIO; break; }
        off+=(size_t)k;
    }
    if (!err && before && fchmod(fd,before->st_mode & 0777)<0) err=errno;
    if (!err && fsync(fd)<0) err=errno;
    if (close(fd)<0 && !err) err=errno;
    if (!err && before) {
        if (lstat(file,&st)<0 || st.st_dev!=before->st_dev ||
            st.st_ino!=before->st_ino || st.st_size!=before->st_size ||
            st.st_mtime!=before->st_mtime || st.st_ctime!=before->st_ctime)
            err=EBUSY;
        else if (rename(temp,file)<0) err=errno;
    } else if (!err && link(temp,file)<0) err=errno;
    if (err || !before) unlink(temp);
    if (err) return fmt("Error saving: %s",strerror(err));
    return fmt("OK: wrote %lu bytes",(unsigned long)n);
}

static char *change(const char *file,const char *path,const char *a,const char *b)
{
    struct stat st;
    int exists=lstat(file,&st)==0;
    char *original=NULL,*updated=NULL,*detail,*result;
    const char *content=a;
    if (!exists && (b || errno!=ENOENT)) return io_error();
    if (exists && (!S_ISREG(st.st_mode) || st.st_nlink!=1 || st.st_uid!=geteuid() ||
                   !(st.st_mode&0200) || (st.st_mode&07000)))
        return strdup("Error: expected a writable, user-owned regular file without links or special permissions");
    if (b) {
        size_t n,left,old=strlen(a),replacement=strlen(b);
        char *pos;
        if (!old) return strdup("Error: empty old_text");
        original=load_text(file,MAX_FILE,&n);
        if (!original) return io_error();
        pos=strstr(original,a);
        if (n>MAX_FILE || !pos || strstr(pos+1,a) || n-old+replacement>MAX_FILE) {
            free(original);
            return strdup("Error: file too large or old_text does not match exactly once");
        }
        left=(size_t)(pos-original);
        updated=malloc(n-old+replacement+1);
        if (!updated) { free(original); return NULL; }
        memcpy(updated,original,left);
        memcpy(updated+left,b,replacement);
        memcpy(updated+left+replacement,pos+old,n-left-old+1);
        free(original);
        content=updated;
    }
    detail=b?NULL:fmt("%s %s\n%s",exists?"Replace":"Create",path,a);
    if (b ? !approve_edit(path,a,b) : (!detail || !approve("write",detail))) result=strdup("Denied by user");
    else result=save_file(file,content,exists?&st:NULL);
    free(detail);
    free(updated);
    return result;
}

struct scan {
    char *text;
    const char *pattern;
    size_t used,bytes;
    int entries,limited,skipped;
};

static void add_line(struct scan *s,const char *pattern,...)
{
    va_list ap;
    int count;
    va_start(ap,pattern);
    count=vsnprintf(s->text+s->used,OUT+1-s->used,pattern,ap);
    va_end(ap);
    if (count<0 || (size_t)count>OUT-s->used) s->limited=1;
    else s->used+=(size_t)count;
}

static void scan_dir(struct scan *s,const char *prefix,int depth)
{
    struct dirent *entry;
    DIR *dir=opendir(".");
    if (!dir) { s->skipped=1; return; }
    while (!s->limited && (entry=readdir(dir))) {
        const char *name=entry->d_name;
        struct stat st;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        if (++s->entries>10000 || s->bytes>=32*MAX_FILE) { s->limited=1; break; }
        if (lstat(name,&st)<0) { s->skipped=1; continue; }
        if (!s->pattern) {
            add_line(s,"%s%s\n",name,S_ISDIR(st.st_mode)?"/":S_ISLNK(st.st_mode)?"@":"");
        } else if (S_ISDIR(st.st_mode) && strcmp(name,".git")) {
            int parent;
            char *path;
            if (depth>=24) { s->skipped=1; continue; }
            parent=open(".",O_RDONLY);
            if (parent<0) { s->skipped=1; continue; }
            if (!enter(name)) { close(parent); s->skipped=1; continue; }
            path=fmt("%s%s/",prefix,name);
            if (path) scan_dir(s,path,depth+1);
            free(path);
            restore(parent);
        } else if (S_ISREG(st.st_mode) && st.st_size<=MAX_FILE) {
            size_t n;
            unsigned line=1;
            char *text,*p,*end;
            s->bytes+=(size_t)st.st_size;
            text=load_text(name,MAX_FILE,&n);
            if (!text) { if (errno!=EILSEQ) s->skipped=1; continue; }
            for (p=text; *p && !s->limited; p=end+1,++line) {
                end=strchr(p,'\n');
                if (end) *end=0;
                if (strstr(p,s->pattern)) add_line(s,"%s%s:%u:%s\n",prefix,name,line,p);
                if (!end) break;
            }
            free(text);
        }
    }
    closedir(dir);
}

static char *project(const char *tool,const char *path,const char *a,const char *b)
{
    char buf[PATH_MAX],*part=buf,*slash;
    if (!*path || *path=='/' || strlen(path)>=sizeof buf)
        return strdup("Error: use a relative project path");
    strcpy(buf,path);
    while ((slash=strchr(part,'/'))) {
        *slash=0;
        if (!strcmp(part,"..")) return strdup("Error: parent traversal denied");
        if (*part && !enter(part)) return io_error();
        part=slash+1;
    }
    if (!strcmp(part,"..")) return strdup("Error: parent traversal denied");
    if (!strcmp(tool,"list") || !strcmp(tool,"grep")) {
        struct scan s;
        memset(&s,0,sizeof s);
        if (*part && !enter(part)) return io_error();
        if (a && (!*a || strlen(a)>1024)) return strdup("Error: pattern must be 1..1024 bytes");
        s.pattern=a;
        s.text=calloc(1,OUT+128);
        if (!s.text) return NULL;
        scan_dir(&s,"",0);
        if (s.limited) strcat(s.text,"\n[truncated: scan limit]");
        if (s.skipped) strcat(s.text,"\n[some entries skipped]");
        if (!*s.text) strcpy(s.text,a?"No matches":"Empty directory");
        return s.text;
    }
    if (!*part) return strdup("Error: missing filename");
    if (!strcmp(tool,"read")) {
        size_t n;
        char *data=load_text(part,OUT,&n);
        if (!data) return io_error();
        if (n>OUT) strcpy(data+OUT-16,"\n[truncated]");
        return data;
    }
    if (!strcasecmp(part,".turboagent-memory.md")) return strdup("Error: use remember for project notes");
    return change(part,path,a,b);
}

static char *execute(const char *tool,const char *value)
{
    const char *cmd[]={"/bin/bash","--noprofile","--norc","-c",value,NULL};
    const char *input=NULL;
    char *raw,*result;
    int status=126;
#ifdef __APPLE__
    if (!strcmp(tool,"applescript")) {
        cmd[0]="/usr/bin/osascript"; cmd[1]="-"; cmd[2]=NULL; input=value;
    } else if (!strcmp(tool,"clipboard_read")) {
        cmd[0]="/usr/bin/pbpaste"; cmd[1]=NULL;
    } else if (!strcmp(tool,"clipboard_write")) {
        cmd[0]="/usr/bin/pbcopy"; cmd[1]=NULL; input=value;
    }
#endif
    if (!approve(tool,value?value:"Send clipboard contents to model")) return strdup("Denied by user");
    raw=process(cmd,input,60,OUT,&status);
    if (!raw) return strdup("Error running command");
    result=fmt("exit %d%s\n%s",status,status==125?" (output limit or exit 125)":status==124?" (timeout or exit 124)":"",raw);
    free(raw);
    return result;
}

char *run_tool(const char *name,cJSON *args)
{
    const struct spec *s;
    const char *values[3]={NULL,NULL,NULL};
    char *out;
    int i,fd,grep;
    if (!name || !cJSON_IsObject(args)) return strdup("Error: expected argument object");
    for (s=specs;s->name && strcmp(name,s->name);++s) {}
    if (!s->name) return strdup("Error: unknown tool");
    for (i=0;s->keys[i];++i) {
        const char *v=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args,s->keys[i]));
        if (!v || strlen(v)>MAX_FILE) return fmt("Error: missing or invalid %s",s->keys[i]);
        values[i]=v;
    }
    if (cJSON_GetArraySize(args)!=i) return strdup("Error: unexpected arguments");
    if (!strcmp(name,"remember")) return remember(values[0]);
    grep=!strcmp(name,"grep");
    if (grep || (s->keys[0] && !strcmp(s->keys[0],"path"))) {
        struct stat root, here;
        const char *home=getenv("HOME");
        if ((!strcmp(name,"read") || grep || !strcmp(name,"list")) &&
            home && !stat(home,&root) && !stat(".",&here) &&
            root.st_ino==here.st_ino && root.st_dev==here.st_dev &&
            !approve(name,grep?values[1]:values[0])) return strdup("Denied by user");
        fd=open(".",O_RDONLY);
        if (fd<0) return io_error();
        out=project(name,grep?values[1]:values[0],grep?values[0]:values[1],values[2]);
        restore(fd);
    } else out=execute(name,values[0]);
    normalize(out);
    return out;
}
