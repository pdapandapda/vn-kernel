#include "util/save_storage.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <zlib.h>
#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif
namespace artc {
namespace {constexpr size_t max_bytes=64*1024*1024;}
void AppendSaveLog(const std::string& directory,const std::string& message) {
#if defined(__SWITCH__)
    const bool enabled=true;
#else
    static const bool enabled=std::getenv("ARTC_SAVE_LOG")!=nullptr;
#endif
    if(!enabled || directory.empty())return;
    std::fprintf(stderr,"[SAVEDBG] %s\n",message.c_str());
    std::fflush(stderr);
    FILE* f=std::fopen((std::filesystem::path(directory)/"artemis_save.log").string().c_str(),"ab");
    if(!f)return;
    std::fputs(message.c_str(),f);
    std::fputc('\n',f);
    std::fclose(f);
}
namespace {
void LogForPath(const std::string& path,const std::string& message) {
    if(path.empty())return;
    AppendSaveLog(std::filesystem::path(path).parent_path().string(),message);
}
}
std::string SavePath(const std::string& directory,const std::string& file) {
    if(directory.empty()||file.empty())return {};
    const auto base=std::filesystem::path(directory).lexically_normal();
    auto target=std::filesystem::path(file).lexically_normal();
    // Game scripts commonly build paths from the engine's savepath value
    // (s.savepath + "/" + name). On POSIX that value starts with '/', so
    // path/directory treats it as absolute. Console device paths such as
    // "sdmc:/kirikiri/..." do NOT start with '/', so joining would double
    // the prefix ("sdmc:/.../sdmc:/..."). Strip an existing save-dir prefix
    // before validating against the base directory.
    const std::string base_text=base.generic_string();
    const std::string target_text=target.generic_string();
    const std::string prefix=base_text.empty()?std::string{}:
        (base_text.back()=='/'?base_text:base_text+"/");
    const size_t colon=target_text.find(':');
    const size_t slash=target_text.find('/');
    const bool device_anchored=colon!=std::string::npos && colon>0 &&
        (slash==std::string::npos || colon<slash);
    if(!prefix.empty() && target_text.rfind(prefix,0)==0) {
        target=std::filesystem::path(target_text.substr(prefix.size()));
    } else if((!target_text.empty() && target_text[0]=='/') || device_anchored) {
        // Anchored somewhere else (previous machine's savepath, another
        // directory, ...): never map it onto disk or double the prefix.
        return {};
    }
    const auto path=(base/target).lexically_normal();
    const auto relative=path.lexically_relative(base);
    if(relative.empty() || relative=="." || *relative.begin()=="..")return {};
    return path.string();
}
bool ReadSaveFile(const std::string& path,std::vector<uint8_t>& out) {
    if(path.find(".dat")!=std::string::npos)
        LogForPath(path,"ReadSaveFile path="+path);
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    if(!in) {
        if(path.find(".dat")!=std::string::npos)
            LogForPath(path,"ReadSaveFile open failed path="+path+" errno="+std::to_string(errno));
        return false;
    }
    const auto size=in.tellg();
    if(size<0 || size>max_bytes) {
        if(path.find(".dat")!=std::string::npos)
            LogForPath(path,"ReadSaveFile bad size="+std::to_string((long long)size)+" path="+path);
        return false;
    }
    std::vector<uint8_t> next(static_cast<size_t>(size));in.seekg(0);
    if(!next.empty() && !in.read(reinterpret_cast<char*>(next.data()),next.size())) {
        if(path.find(".dat")!=std::string::npos)
            LogForPath(path,"ReadSaveFile read failed path="+path);
        return false;
    }
    out=std::move(next);return true;
}
bool WriteSaveFile(const std::string& path,const std::vector<uint8_t>& bytes) {
    if(path.empty() || bytes.size()>max_bytes)return false;
    LogForPath(path,"WriteSaveFile path="+path+" bytes="+std::to_string(bytes.size()));
    static std::atomic<uint64_t> serial{0};
    const auto tmp=path+".tmp."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+
        "."+std::to_string(++serial);
    bool ok=false;
#if !defined(_WIN32)
    const int fd=open(tmp.c_str(),O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0) {
        LogForPath(path,"WriteSaveFile open tmp failed errno="+std::to_string(errno));
        return false;
    }
    size_t done=0;
    while(done<bytes.size()) {
        const auto n=write(fd,bytes.data()+done,bytes.size()-done);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;done+=n;
    }
    const int synced=fsync(fd);
    ok=done==bytes.size() && synced==0;
    const int synced_errno=errno;
    const int closed=close(fd);
    if(closed!=0)ok=false;
    LogForPath(path,"WriteSaveFile tmp write done="+std::to_string(done)+
        " fsync="+std::to_string(synced)+" errno="+std::to_string(synced_errno)+
        " close="+std::to_string(closed));
#else
    {std::ofstream out(std::filesystem::path(tmp),std::ios::binary|std::ios::trunc);
     if(out){out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());out.flush();ok=bool(out);}}
#endif
    if(ok) {
        if(std::rename(tmp.c_str(),path.c_str())!=0) {
            LogForPath(path,"WriteSaveFile rename failed errno="+std::to_string(errno));
#ifdef __SWITCH__
            // Horizon fsFsRenameFile refuses to overwrite an existing target;
            // remove it first and fall back to a direct rewrite if needed.
            std::remove(path.c_str());
            if(std::rename(tmp.c_str(),path.c_str())!=0) {
                const int rename_errno=errno;
                LogForPath(path,"WriteSaveFile rename2 failed errno="+std::to_string(rename_errno));
                std::remove(tmp.c_str());
                const int fd2=open(path.c_str(),O_CREAT|O_TRUNC|O_WRONLY,0600);
                if(fd2>=0) {
                    size_t off=0;
                    while(off<bytes.size()) {
                        const auto n=write(fd2,bytes.data()+off,bytes.size()-off);
                        if(n<0 && errno==EINTR)continue;
                        if(n<=0)break;
                        off+=n;
                    }
                    const int synced2=fsync(fd2);
                    ok=off==bytes.size() && synced2==0;
                    const int synced2_errno=errno;
                    const int closed2=close(fd2);
                    if(closed2!=0)ok=false;
                    LogForPath(path,"WriteSaveFile fallback fd2 write="+std::to_string(off)+
                        " fsync="+std::to_string(synced2)+" errno="+std::to_string(synced2_errno)+
                        " close="+std::to_string(closed2)+" ok="+std::to_string((int)ok));
                } else {
                    LogForPath(path,"WriteSaveFile fallback open failed errno="+std::to_string(errno));
                    ok=false;
                }
            }
#else
            ok=false;
#endif
        }
    }
    if(!ok)std::remove(tmp.c_str());
    LogForPath(path,std::string("WriteSaveFile ")+(ok?"ok":"FAILED"));
    return ok;
}
bool EncodeVariableBank(const VariableBank& vars,bool checkpoint,std::vector<uint8_t>& out) {
    if(vars.size()>65536)return false;
    std::vector<uint8_t> bytes;
    auto put=[&](uint32_t n){for(int i=0;i<4;++i)bytes.push_back(uint8_t(n>>(i*8)));};
    if(checkpoint){bytes={'A','R','C','V'};put(1);}
    put(vars.size());
    for(const auto& v:vars) {
        if(v.first.size()>1024*1024 || v.second.size()>16*1024*1024 ||
           bytes.size()+v.first.size()+v.second.size()+12>max_bytes)return false;
        put(v.first.size());bytes.insert(bytes.end(),v.first.begin(),v.first.end());
        put(v.second.size());bytes.insert(bytes.end(),v.second.begin(),v.second.end());
    }
    if(checkpoint)put(crc32(0,bytes.data(),bytes.size()));
    out=std::move(bytes);return true;
}
bool DecodeVariableBank(const std::vector<uint8_t>& bytes,bool checkpoint,VariableBank& out) {
    if(bytes.size()<4 || bytes.size()>max_bytes)return false;
    size_t pos=0,end=bytes.size();bool valid=true;
    auto get=[&]()->uint32_t {
        if(end-pos<4){valid=false;return 0;}
        uint32_t n=0;for(int i=0;i<4;++i)n|=uint32_t(bytes[pos++])<<(i*8);return n;
    };
    if(checkpoint) {
        if(bytes.size()<16 || std::string(bytes.begin(),bytes.begin()+4)!="ARCV")return false;
        pos=4;if(get()!=1)return false;
        pos=bytes.size()-4;const auto expected=get();
        if(crc32(0,bytes.data(),bytes.size()-4)!=expected)return false;
        pos=8;end=bytes.size()-4;
    }
    const auto count=get();if(count>65536)return false;VariableBank next;
    auto string=[&](size_t max)->std::string {
        const auto n=get();if(!valid||n>max||n>end-pos){valid=false;return {};}
        std::string s(reinterpret_cast<const char*>(bytes.data()+pos),n);pos+=n;return s;
    };
    for(uint32_t i=0;i<count;++i){auto k=string(1024*1024),v=string(16*1024*1024);
        if(!valid || !next.emplace(std::move(k),std::move(v)).second)return false;}
    if(!valid||pos!=end)return false;out=std::move(next);return true;
}
}
