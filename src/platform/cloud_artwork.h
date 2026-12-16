#pragma once

#include "platform/cloudcore.h"
#include "net/mobile_image.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace rta::platform::cloud_artwork {
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<unsigned char>;
constexpr size_t maxBytes = rta::net::mobile_image::max_source;

inline std::string asciiLower(std::string name) {
    for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    return name;
}

inline bool isImageFilename(std::string_view name) {
    if (name.empty() || name.find_first_of("/\\\r\n\0") != std::string_view::npos) return false;
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos) return false;
    const auto ext = asciiLower(std::string(name.substr(dot + 1)));
    return ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" || ext == "gif" || ext == "bmp";
}

inline std::string_view parent(std::string_view uri) {
    const auto mount = uri.find('/', 10); // after rlcloud://
    const auto slash = uri.rfind('/');
    if (!uri.starts_with("rlcloud://") || mount == std::string_view::npos || slash + 1 >= uri.size()) return {};
    return uri.substr(0, slash);
}

inline uint32_t be32(const unsigned char* b) {
    return (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
}
inline uint32_t le32(const unsigned char* b) {
    return (uint32_t(b[3]) << 24) | (uint32_t(b[2]) << 16) | (uint32_t(b[1]) << 8) | b[0];
}
inline uint64_t be64(const unsigned char* b) { return (uint64_t(be32(b)) << 32) | be32(b+4); }
inline uint64_t le64(const unsigned char* b) { return (uint64_t(le32(b+4)) << 32) | le32(b); }
inline uint32_t syncsafe(const unsigned char* b) {
    if ((b[0]|b[1]|b[2]|b[3]) & 0x80) return 0;
    return (uint32_t(b[0]) << 21) | (uint32_t(b[1]) << 14) | (uint32_t(b[2]) << 7) | b[3];
}

struct Image {
    Bytes bytes;
    std::string mime;
    const char* source;
};
using Art = std::shared_ptr<const Image>;

inline Art validated(Bytes bytes, const char* source) {
    if (bytes.size() <= 128 || bytes.size() > maxBytes) return {};
    std::string data(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    const auto mime = rta::net::mobile_image::mime(data);
    if (mime.empty() || rta::net::mobile_image::thumbnail(data,64,2).empty()) return {};
    return std::make_shared<const Image>(Image{std::move(bytes),std::string(mime),source});
}

// The DLL limits each Range call to 1 MiB. Small metadata-header reads share
// an 8 KiB window. Skipping audio chunks changes the offset without reading them.
class Reader {
public:
    explicit Reader(const std::string& uri) : file_(uri) {}
    uint64_t size() const { return static_cast<uint64_t>(std::max(0LL,file_.size())); }
    bool read(uint64_t offset, void* output, size_t size) {
        if (offset > this->size() || size > this->size()-offset) return false;
        if (size <= window_.size()) {
            if (offset < start_ || offset-start_ > length_ || size > length_-(offset-start_)) {
                start_ = offset;
                length_ = 0;
                const auto want = static_cast<size_t>(std::min<uint64_t>(window_.size(),this->size()-offset));
                if (!range(offset,window_.data(),want)) return false;
                length_ = want;
            }
            std::memcpy(output,window_.data()+static_cast<size_t>(offset-start_),size);
            return true;
        }
        return range(offset,output,size);
    }
    Bytes bytes(uint64_t offset, uint64_t count) {
        if (!count || count > maxBytes || offset > size() || count > size()-offset) return {};
        Bytes data(static_cast<size_t>(count));
        return read(offset,data.data(),data.size()) ? data : Bytes{};
    }
private:
    bool range(uint64_t offset, void* output, size_t size) {
        auto* out = static_cast<unsigned char*>(output);
        while (size) {
            if (Clock::now() > deadline_ || requests_++ >= 40) throw std::runtime_error("cloud artwork read limit");
            const auto count = std::min<size_t>(size,1u<<20);
            file_.read(static_cast<long long>(offset),out,static_cast<int>(count));
            out += count;
            offset += count;
            size -= count;
        }
        return true;
    }
    const Clock::time_point deadline_ = Clock::now()+std::chrono::seconds(15);
    CloudCore::Reader file_;
    std::array<unsigned char,16384> window_{};
    uint64_t start_ = 0;
    size_t length_ = 0;
    int requests_ = 0;
};

inline Art id3Image(Bytes body,bool shortMime) {
    const auto mimeEnd = shortMime && body.size() >= 5 ? body.begin()+4 :
        (body.size() > 1 ? std::find(body.begin()+1,body.end(),0) : body.end());
    if (body.size() < 5 || mimeEnd >= body.end()-2 || body[0] > 3) return {};
    auto start = mimeEnd+1; // starts just after the picture type (PIC has no MIME terminator)
    if (!shortMime) ++start;
    if (body[0] == 1 || body[0] == 2) {
        while (body.end()-start >= 2 && (*start || *(start+1))) start += 2;
        if (body.end()-start < 2) return {};
        start += 2;
    } else {
        start=std::find(start,body.end(),0);
        if (start==body.end()) return {};
        ++start;
    }
    body.erase(body.begin(),start);
    return validated(std::move(body),"embed");
}

inline Art id3(Reader& r,uint64_t off,uint64_t avail) {
    unsigned char h[10];
    if (avail < 10 || !r.read(off,h,sizeof h) || std::memcmp(h,"ID3",3)) return {};
    const int version = h[3];
    if (version < 2 || version > 4 || h[5] & 0x80) return {};
    const uint64_t end = 10ull + syncsafe(h+6);
    if (end > avail) return {};
    uint64_t p = 10;
    if (h[5] & 0x40) {
        unsigned char ext[4];
        if (version == 2 || end-p < sizeof ext || !r.read(off+p,ext,sizeof ext)) return {};
        p += version == 4 ? syncsafe(ext) : 4ull+be32(ext);
    }
    Art first;
    const size_t header = version == 2 ? 6 : 10;
    for (unsigned frames=0;p <= end && end-p >= header && frames<512;++frames) {
        if (!r.read(off+p,h,header) || !h[0]) break;
        const uint64_t len = version == 2 ? be32(h+2)&0x00ffffffu : version == 3 ? be32(h+4) : syncsafe(h+4);
        if (!len || len > end-p-header) break;
        if ((version == 2 && !std::memcmp(h,"PIC",3)) ||
            (version > 2 && !std::memcmp(h,"APIC",4) && h[9]==0)) {
            auto body=r.bytes(off+p+header,len);
            if (body.size()>4) {
                const auto mimeEnd=version==2?body.begin()+4:std::find(body.begin()+1,body.end(),0);
                const bool front=mimeEnd<body.end() && (version==2?*mimeEnd==3:
                    (mimeEnd+1<body.end() && *(mimeEnd+1)==3));
                auto image=id3Image(std::move(body),version==2);
                if (image && front) return image;
                if (image && !first) first=std::move(image);
            }
        }
        p += header+len;
    }
    return first;
}

inline Art flac(Reader& r,uint64_t start) {
    Art first;
    for (uint64_t p=start+4, blocks=0;blocks<256;++blocks) {
        unsigned char h[4];
        if (!r.read(p,h,sizeof h)) break;
        const uint64_t len = be32(h)&0x00ffffffu;
        p += 4;
        if (len > r.size()-p) break;
        if ((h[0]&0x7f)==6 && len>=32) {
            unsigned char f[8], d[4];
            if (!r.read(p,f,sizeof f)) break;
            const uint64_t mime=be32(f+4);
            if (mime <= len-32 && r.read(p+8+mime,d,sizeof d)) {
                const uint64_t desc=be32(d);
                const uint64_t data=32+mime+desc;
                if (data<=len && r.read(p+data-4,d,sizeof d) && be32(d)<=len-data) {
                    auto image=validated(r.bytes(p+data,be32(d)),"embed");
                    if (image && be32(f)==3) return image;
                    if (image && !first) first=std::move(image);
                }
            }
        }
        if (h[0]&0x80) break;
        p += len;
    }
    return first;
}

inline Art isoCover(Reader& r,uint64_t p,uint64_t end,unsigned& remaining,bool cover=false) {
    while (p <= end && end-p >= 8 && remaining) {
        --remaining;
        unsigned char h[16];
        if (!r.read(p,h,8)) break;
        const std::string_view type(reinterpret_cast<char*>(h+4),4);
        uint64_t len=be32(h), skip=8;
        if (len==1) {
            if (end-p<16 || !r.read(p+8,h+8,8)) break;
            len=be64(h+8);
            skip=16;
        } else if (!len) len=end-p;
        if (len<skip || len>end-p) break;
        if (cover && type=="data" && len>skip+8) {
            if (auto image=validated(r.bytes(p+skip+8,len-skip-8),"embed")) return image;
        } else if (type=="moov" || type=="udta" || type=="meta" || type=="ilst" || type=="covr") {
            if (type=="meta") skip+=4;
            // Limited atom count also caps recursive depth; media data is skipped.
            if (skip<len) if (auto image=isoCover(r,p+skip,p+len,remaining,type=="covr")) return image;
        }
        p+=len;
    }
    return {};
}

inline Art chunkImage(Reader& r,uint64_t p,uint64_t end,bool dff,bool little) {
    const uint64_t header=dff?12:8;
    for (unsigned chunks=0;chunks<256 && p<=end && end-p>=header;++chunks) {
        unsigned char h[12];
        if (!r.read(p,h,static_cast<size_t>(header))) break;
        const uint64_t count=dff?be64(h+4):little?le32(h+4):be32(h+4);
        p += header;
        if (count>end-p) break;
        if (!std::memcmp(h,"ID3 ",4) || !std::memcmp(h,"id3 ",4)) {
            if (auto image=id3(r,p,count)) return image;
        }
        p += count;
        if (count%2 && p<end) ++p;
    }
    return {};
}

inline Art embedded(const std::string& uri) {
    const auto dot=uri.rfind('.');
    if (dot==std::string::npos) return {};
    const auto ext=asciiLower(uri.substr(dot+1));
    if (ext!="flac" && ext!="mp3" && ext!="mp2" && ext!="dsf" && ext!="dff" &&
        ext!="wav" && ext!="aiff" && ext!="aif" && ext!="m4a" && ext!="mp4" && ext!="alac") return {};
    Reader r(uri);
    unsigned char h[28];
    if (!r.read(0,h,sizeof h)) return {};
    uint64_t start=0;
    if (!std::memcmp(h,"ID3",3)) {
        if (auto image=id3(r,0,r.size())) return image;
        start=10ull+syncsafe(h+6)+(h[3]==4 && (h[5]&0x10)?10:0);
        if (!r.read(start,h,sizeof h)) return {};
    }
    if (!std::memcmp(h,"fLaC",4)) return flac(r,start);
    if (!std::memcmp(h,"DSD ",4)) {
        const auto off=le64(h+20);
        if (off && off<r.size()) return id3(r,off,r.size()-off);
    } else if (!std::memcmp(h,"FRM8",4) && !std::memcmp(h+12,"DSD ",4)) {
        return chunkImage(r,16,r.size(),true,false);
    } else if (!std::memcmp(h,"RIFF",4) || !std::memcmp(h,"FORM",4)) {
        return chunkImage(r,12,r.size(),false,h[0]=='R');
    } else if (ext=="m4a" || ext=="mp4" || ext=="alac") {
        unsigned atoms=256;
        return isoCover(r,0,r.size(),atoms);
    }
    return {};
}

struct Files {
    std::map<std::string,std::string> images; // matched name to provider spelling
};

inline Files listImages(const std::string& directory) {
    const auto slash=directory.find('/',10);
    const auto mount=directory.substr(10,slash==std::string::npos ? slash : slash-10);
    CloudCore::ScanReader reader(CloudCore::instance(),{},mount);
    Files out;
    int offset=0;
    for (unsigned pages=0;pages<8;++pages) {
        const auto listing=reader.page(slash==std::string::npos?"/":directory.substr(slash),offset,false);
        if (!listing["ok"].b || listing["items"].type!=rta::net::Json::Arr) throw std::runtime_error("cloud artwork listing");
        for (const auto& item:listing["items"].arr) {
            const auto& name=item["name"].str;
            const auto size=item["size"].num;
            if (item["is_dir"].b || size>maxBytes || name.empty() || name.find_first_of("/\\\r\n")!=std::string::npos ||
                name.find('\0')!=std::string::npos) continue;
            const auto dot=name.rfind('.');
            if (dot==std::string::npos) continue;
            const auto ext=asciiLower(name.substr(dot+1));
            if (ext=="jpg" || ext=="jpeg" || ext=="png" || ext=="webp" || ext=="gif" || ext=="bmp")
                out.images.try_emplace(asciiLower(name),name);
        }
        const auto next=listing["nextOffset"].num;
        if (next<=offset || next>1'000'000) break;
        offset=static_cast<int>(next);
    }
    return out;
}

class Cache {
public:
    void seedAccountImages(const std::string& mount, const std::vector<std::string>& scopes,
                           const std::map<std::string, std::vector<std::string>>& dirImages) {
        if (mount.empty()) return;
        SeededAccount next;
        for (const auto& s : scopes) {
            auto norm = normalizeScope(s);
            if (!norm.empty()) next.scopes.push_back(std::move(norm));
        }
        std::sort(next.scopes.begin(), next.scopes.end());
        next.scopes.erase(std::unique(next.scopes.begin(), next.scopes.end()), next.scopes.end());
        for (const auto& [rawDir, names] : dirImages) {
            const auto norm = normalizeScope(rawDir);
            if (norm.empty()) continue;
            auto files = std::make_shared<Files>();
            for (const auto& name : names) {
                if (isImageFilename(name)) files->images.try_emplace(asciiLower(name), name);
            }
            if (!files->images.empty()) next.byDir[norm] = std::move(files);
        }
        std::lock_guard lock(seedMu_);
        if (next.scopes.empty() && next.byDir.empty()) seededAccounts_.erase(mount);
        else seededAccounts_.insert_or_assign(mount, std::move(next));
    }
    void clearAccountImages(const std::string& mount) {
        std::lock_guard lock(seedMu_);
        seededAccounts_.erase(mount);
    }
    std::shared_ptr<const Files> seededDirectoryFiles(const std::string& directory) const {
        if (!directory.starts_with("rlcloud://")) return {};
        const auto slash = directory.find('/', 10);
        const auto mount = directory.substr(10, slash == std::string::npos ? slash : slash - 10);
        if (mount.empty()) return {};
        const std::string rel = normalizeScope(slash == std::string::npos ? "/" : directory.substr(slash));
        std::lock_guard lock(seedMu_);
        const auto it = seededAccounts_.find(mount);
        if (it == seededAccounts_.end()) return {};
        if (const auto dirIt = it->second.byDir.find(rel); dirIt != it->second.byDir.end()) {
            return dirIt->second;
        }
        for (const auto& scope : it->second.scopes) {
            if (scope == "/" || rel == scope ||
                (rel.size() > scope.size() && rel.starts_with(scope) && rel[scope.size()] == '/')) {
                static const auto emptyFiles = std::make_shared<const Files>();
                return emptyFiles;
            }
        }
        return {};
    }
    std::vector<std::string> seededArtSubdirs(const std::string& directory,
                                              const std::function<bool(const std::string&)>& match) const {
        if (!directory.starts_with("rlcloud://")) return {};
        const auto slash = directory.find('/', 10);
        const auto mount = directory.substr(10, slash == std::string::npos ? slash : slash - 10);
        if (mount.empty()) return {};
        const std::string rel = normalizeScope(slash == std::string::npos ? "/" : directory.substr(slash));
        const std::string prefix = (rel == "/") ? "/" : (rel + "/");
        std::vector<std::string> subdirs;
        std::lock_guard lock(seedMu_);
        const auto it = seededAccounts_.find(mount);
        if (it == seededAccounts_.end()) return {};
        for (auto dirIt = it->second.byDir.lower_bound(prefix); dirIt != it->second.byDir.end(); ++dirIt) {
            if (!dirIt->first.starts_with(prefix)) break;
            const auto tail = std::string_view(dirIt->first).substr(prefix.size());
            if (tail.empty() || tail.find('/') != std::string_view::npos) continue;
            const std::string child(tail);
            if (match(child)) {
                subdirs.push_back(child);
                if (subdirs.size() >= 4) break;
            }
        }
        return subdirs;
    }
    bool directoryCoveredBySeed(const std::string& directory) const {
        return seededDirectoryFiles(directory) != nullptr;
    }
    Files listDirectoryImages(const std::string& directory) {
        if (const auto listed = lookup(directories_, directory)) return *listed->value;
        if (const auto seeded = seededDirectoryFiles(directory)) return *seeded;
        auto files = std::make_shared<const Files>(listImages(directory));
        save(directories_, directory, files, 0, std::chrono::minutes(10), 1024);
        return *files;
    }

    Art get(const std::string& uri,long long modified,long long fileSize,bool shared,bool cachedOnly=false) {
        const auto directory=parent(uri);
        if (directory.empty()) return {};
        const std::string key=uri+'\0'+std::to_string(modified)+':'+std::to_string(fileSize)+(shared?":shared":":own");
        if (auto found=lookup(images_,key)) return found->value;
        if (cachedOnly) return {};
        // Refuse additional cold work while a page of image requests is in flight.
        // The UI can retry and no negative result is recorded on saturation.
        if (!work_.try_acquire_for(std::chrono::seconds(10))) return {};
        struct Release { std::counting_semaphore<6>& s; ~Release(){s.release();} } release{work_};
        std::unique_lock slot(slots_[std::hash<std::string>{}(key)%slots_.size()]);
        if (auto found=lookup(images_,key)) return found->value;
        bool retry=false;
        Art picture;
        try { picture=embedded(uri); } catch (...) { retry=true; }
        if (!picture) {
            try {
                const std::string path(directory);
                const auto listed=lookup(directories_,path);
                const auto seeded=listed?std::shared_ptr<const Files>{}:seededDirectoryFiles(path);
                const auto files=listed?listed->value:(seeded?seeded:std::make_shared<const Files>(listImages(path)));
                if (!listed && !seeded) save(directories_,path,files,0,std::chrono::minutes(10),1024);
                const auto leaf=uri.substr(directory.size()+1);
                const auto stem=asciiLower(leaf.substr(0,leaf.rfind('.')));
                picture=sidecar(path,*files,stem);
                if (!picture && shared) {
                    for (const char* name:{"cover","folder","front","00 front","01 front","00 cover","01 front cover","front cover","01 cover art","cover art","album","cover_1","cover_01","cover_2","cover_02","cover_big","cover1","cover2","jacket","jaket","artwork","00","0000","01"}) {
                        if (name!=stem && (picture=sidecar(path,*files,name))) break;
                    }
                    if (!picture) {
                        for (const auto& [lowName, origName] : files->images) {
                            const auto dotPos = lowName.rfind('.');
                            const std::string s = dotPos == std::string::npos ? lowName : lowName.substr(0, dotPos);
                            if (s == "back" || s.starts_with("back ") || s.starts_with("back_") ||
                                s.find("back cover") != std::string::npos || s == "cd" || s == "disc" ||
                                s.starts_with("disc ") || s.starts_with("cd ") || s == "obi" ||
                                s.find("booklet") != std::string::npos || s == "inlay" || s == "tray" ||
                                s.find("tracklist") != std::string::npos || s == "info" || s == "scan") {
                                continue;
                            }
                            if (!s.empty() && s != stem && (picture = sidecar(path, *files, s))) break;
                        }
                    }
                }
            } catch (...) { retry=true; }
        }
        save(images_,key,picture,picture?picture->bytes.size():0,
             picture?std::chrono::minutes(30):retry?std::chrono::seconds(15):std::chrono::minutes(5),1024);
        return picture;
    }

private:
    struct SeededAccount {
        std::vector<std::string> scopes;
        std::map<std::string, std::shared_ptr<const Files>> byDir;
    };
    static std::string normalizeScope(std::string_view raw) {
        if (raw.empty() || raw == "/") return "/";
        std::string s(raw);
        while (!s.empty() && s.back() == '/') s.pop_back();
        if (s.empty()) return "/";
        if (s.front() != '/') s.insert(s.begin(), '/');
        return s;
    }
    mutable std::mutex seedMu_;
    std::map<std::string, SeededAccount> seededAccounts_;
    template<class T> struct Entry {
        T value;
        Clock::time_point expiry,used;
        size_t bytes;
    };
    template<class T> using Entries=std::map<std::string,Entry<T>>;
    template<class T> std::optional<Entry<T>> lookup(Entries<T>& entries,const std::string& key) {
        std::lock_guard lock(mu_);
        const auto it=entries.find(key);
        if (it==entries.end() || it->second.expiry<=Clock::now()) return {};
        it->second.used=Clock::now();
        return it->second;
    }
    template<class T> void save(Entries<T>& entries,const std::string& key,T value,size_t size,
                                Clock::duration ttl,size_t bound) {
        std::lock_guard lock(mu_);
        const auto now=Clock::now();
        entries.insert_or_assign(key,Entry<T>{std::move(value),now+ttl,now,size});
        size_t bytes=0;
        for (const auto& entry:entries) bytes+=entry.second.bytes;
        while (entries.size()>bound || bytes>48u*1024*1024) {
            const auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){
                return a.second.used<b.second.used;
            });
            bytes-=oldest->second.bytes;
            entries.erase(oldest);
        }
    }
    Art sidecar(const std::string& dir,const Files& files,const std::string& stem) {
        for (const char* ext:{".jpg",".jpeg",".png",".webp",".gif",".bmp"}) {
            const auto it=files.images.find(stem+ext);
            if (it==files.images.end()) continue;
            const auto uri=dir+'/'+it->second;
            if (const auto found=lookup(sidecars_,uri)) {
                if (found->value) return found->value;
                continue;
            }
            Reader r(uri);
            auto image=validated(r.bytes(0,r.size()),"dir");
            save(sidecars_,uri,image,image?image->bytes.size():0,std::chrono::minutes(5),128);
            if (image) return image;
        }
        return {};
    }
    std::mutex mu_;
    std::array<std::mutex,64> slots_;
    std::counting_semaphore<6> work_{6};
    Entries<Art> images_,sidecars_;
    Entries<std::shared_ptr<const Files>> directories_;
};

inline Cache& cache() {
    static Cache instance;
    return instance;
}
}
