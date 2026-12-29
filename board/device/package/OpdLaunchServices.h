// OPD2404 22G100. Only consider the mobile LaunchServices cache seen on this
// build. Leave recovery, validation and incremental updates to LaunchServices.
// Missing or ambiguous stores continue through the board's usual cold path.
#pragma once
enum { OpdLSBlock = 65536, OpdLSTail = 40 };
static unsigned
opd_ls_records(const uint8_t *bytes, size_t length, unsigned found)
{
    static const char *const ids[] = {"com.apple.mobilesafari", "com.apple.mobileslideshow", "com.apple.Preferences"};
    for (size_t n=0; n<3; ++n) {
        if (found & (1u << n)) continue;
        const size_t size = strlen(ids[n]);
        for (size_t i=0; i+size<=length; ++i) {
            if (bytes[i]=='c' && !memcmp(bytes+i, ids[n], size)) {
                found |= 1u << n;
                break;
            }
        }
    }
    return found;
}
#ifdef KERNEL
static int
opd_ls_complete(char *path, const char *parent, const char *container, const char *file, vfs_context_t ctx)
{
    if (strcmp(file,"com.apple.LaunchServices-6291460-v2.csstore")) return 0;
    static const char *const markers[] = {"dirty", "error", "syncInterrupted"};
    for (unsigned i=0; i<3; ++i) {
        snprintf(path,256,"%s/%s/Library/Caches/com.apple.LaunchServices.%s",parent,container,markers[i]);
        vnode_t marker = NULLVP;
        const int status = vnode_lookup(path, 0, &marker, ctx);
        if (!status) vnode_put(marker);
        if (status != ENOENT) return 0;
    }
    snprintf(path,256,"%s/%s/Library/Caches/%s",parent,container,file);
    vnode_t vp = NULLVP;
    if (vnode_open(path,FREAD|O_NOFOLLOW,0,0,&vp,ctx)) return 0;
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va,va_data_size);
    unsigned found = 0;
    if (vnode_vtype(vp)==VREG && !vnode_getattr(vp,&va,ctx) &&
        va.va_data_size>=1024u*1024 && va.va_data_size<=64u*1024*1024) {
        uint8_t *buf = kalloc_data(OpdLSBlock+OpdLSTail,Z_WAITOK);
        if (buf) {
            unsigned tail = 0;
            for (uint64_t pos=0; pos<va.va_data_size && found!=7; pos+=OpdLSBlock) {
                int bytes = (int)MIN(va.va_data_size-pos,(uint64_t)OpdLSBlock), resid = 0;
                if (vn_rdwr(UIO_READ,vp,(caddr_t)(buf+tail),bytes,(off_t)pos,UIO_SYSSPACE,
                    0,vfs_context_ucred(ctx),&resid,vfs_context_proc(ctx)) || resid) break;
                found = opd_ls_records(buf,tail+bytes,found);
                if (bytes==OpdLSBlock) {
                    memmove(buf,buf+tail+bytes-OpdLSTail,OpdLSTail);
                    tail = OpdLSTail;
                }
            }
            kfree_data(buf,OpdLSBlock+OpdLSTail);
        }
    }
    vnode_close(vp,FREAD,ctx);
    return found==7;
}
#endif
