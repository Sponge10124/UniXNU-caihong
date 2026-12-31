#include <sys/param.h>
#include <sys/vnode.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/fsctl.h>

struct identity { uint64_t file; uint32_t fs; int valid, graft; };
static int service_path(const char *path,struct identity *id)
{
    vnode_t vp = NULL;
    int rc = vnode_lookup(path, 0, &vp, vfs_context_current());
    if (rc) return rc;
    rc = vnode_isreg(vp) ? 0 : EFTYPE;
    if (!rc && id) {
        // A successful lookup through bindfs does not establish APFS graft membership.
        fsioc_get_graft_info_t info = {0};
        int err = VNOP_IOCTL(vp,FSIOC_GET_GRAFT_INFO,(caddr_t)&info,0,vfs_context_kernel());
        id->graft = err ? -err : !!info.ggi_is_in_graft;
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_WANTED(&va,va_fileid);
        VATTR_WANTED(&va,va_fsid);
        if (!vnode_getattr(vp,&va,vfs_context_current()) && VATTR_IS_SUPPORTED(&va,va_fileid) && VATTR_IS_SUPPORTED(&va,va_fsid))
            *id=(struct identity){va.va_fileid,va.va_fsid,1,id->graft};
    }
    vnode_put(vp);
    return rc;
}

#define EXT "/System/Library/ExtensionKit/Extensions/"
#define CHECK(ext,exe) EXT ext "Extension.appex/com.apple.WebKit." exe
void cai_service_result(unsigned id,int base,int os,int same,int base_graft,int os_graft);
void cai_check_services(void);
void cai_check_services(void)
{
    static const char *const paths[] = {
        "/usr/sbin/bluetoothd", "/usr/sbin/BlueTool",
        CHECK("GPU","GPU"), CHECK("WebContent","WebContent"),
        CHECK("Networking","Networking"),
        CHECK("WebContentEnhancedSecurity","WebContent.EnhancedSecurity"),
        CHECK("WebContentCaptivePortal","WebContent.CaptivePortal")
    };
    // Retry failed lookups on a later sample. No path lookup in frame submission.
    static unsigned reports;
    static int result[7][2];
    static struct identity ids[7][2];
    if (reports++ % 10) return;
    for (unsigned i=0; i<sizeof(paths)/sizeof(paths[0]); ++i) {
        int base=result[i][0], os=result[i][1];
        if(reports==1 || base)base=service_path(paths[i],i<2?NULL:&ids[i][0]);
        if(i<2)os=-1;
        if (i>=2 && (reports==1 || os)) {
            char path[192];
            int n=snprintf(path,sizeof(path),"/System/Cryptexes/OS%s",paths[i]);
            os=n>0 && (size_t)n<sizeof(path) ? service_path(path,&ids[i][1]) : ENAMETOOLONG;
        }
        result[i][0]=base;
        result[i][1]=os;
        const struct identity *a=&ids[i][0],*b=&ids[i][1];
        int same=(a->valid && b->valid) ? (a->file==b->file && a->fs==b->fs) : -1;
        cai_service_result(i,base,os,same,i<2 || base ? -1 : a->graft,i<2 || os ? -1 : b->graft);
    }
}
