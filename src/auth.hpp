#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <filesystem>
#include <string>
#include <stdexcept>
#include <utility>

namespace nil::auth {
using std::string;
using std::filesystem::path;

inline bool valid(const string& key){
    return !key.empty()&&key.size()<=4096&&
        key.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-")==string::npos;
}
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value):h(value){}
    Handle(const Handle&)=delete;
    ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
};
struct Blob {
    DATA_BLOB data{};
    Blob()=default;
    Blob(const Blob&)=delete;
    ~Blob(){
        if(data.pbData){
            SecureZeroMemory(data.pbData,data.cbData);
            LocalFree(data.pbData);
        }
    }
};
inline void check(bool ok){if(!ok)throw std::runtime_error("本地凭据不可用");}
inline void verify(HANDLE h,bool directory){
    BY_HANDLE_FILE_INFORMATION info{};
    check(GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&
        bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==directory&&(directory||info.nNumberOfLinks==1));
}
inline HANDLE directory(const path& p){
    Handle h(CreateFileW(p.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    verify(h.h,true);
    return std::exchange(h.h,INVALID_HANDLE_VALUE);
}
// Pin both parents without FILE_SHARE_DELETE while touching the credential.
struct Store {
    Handle data,credentials;
    path file;
    explicit Store(const path& root):data(directory(root/"data")),
        credentials(directory(root/"data/credentials")),file(root/"data/credentials/deepseek.dpapi"){}
    bool read(string* key=nullptr)const{
        Handle h(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(h.h==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_FILE_NOT_FOUND)return false;
        verify(h.h,false);
        LARGE_INTEGER size{};
        check(GetFileSizeEx(h.h,&size)&&size.QuadPart>0&&size.QuadPart<=65536);
        string bytes(size.LowPart,'\0');
        DWORD n=0;
        check(ReadFile(h.h,bytes.data(),size.LowPart,&n,nullptr)&&n==size.LowPart);
        DATA_BLOB encrypted{n,reinterpret_cast<BYTE*>(bytes.data())};
        Blob plain;
        check(CryptUnprotectData(&encrypted,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&plain.data));
        string value(reinterpret_cast<char*>(plain.data.pbData),plain.data.cbData);
        check(valid(value));
        if(key)*key=value;
        SecureZeroMemory(value.data(),value.size());
        return true;
    }
    void save(const string& key)const{
        check(valid(key));
        bool replace=read(); // A corrupt or foreign file requires explicit clear.
        DATA_BLOB plain{DWORD(key.size()),reinterpret_cast<BYTE*>(const_cast<char*>(key.data()))};
        Blob encrypted;
        check(CryptProtectData(&plain,L"Nil DeepSeek",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted.data));
        ULONGLONG id;
        check(BCryptGenRandom(nullptr,reinterpret_cast<BYTE*>(&id),sizeof id,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0);
        auto tmp=file.parent_path()/(std::to_string(id)+".tmp");
        Handle h(CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        check(h.h!=INVALID_HANDLE_VALUE);
        DWORD n=0;
        bool written=WriteFile(h.h,encrypted.data.pbData,encrypted.data.cbData,&n,nullptr)&&
            n==encrypted.data.cbData&&FlushFileBuffers(h.h);
        CloseHandle(std::exchange(h.h,INVALID_HANDLE_VALUE));
        if(!written||!MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))){
            DeleteFileW(tmp.c_str());
            check(false);
        }
    }
    void clear()const{
        Handle h(CreateFileW(file.c_str(),DELETE|FILE_READ_ATTRIBUTES,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(h.h==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_FILE_NOT_FOUND)return;
        verify(h.h,false);
        FILE_DISPOSITION_INFO disposition{TRUE};
        check(SetFileInformationByHandle(h.h,FileDispositionInfo,&disposition,sizeof disposition));
    }
};
struct Access {
    path root;
    string source="未设置";
    string start(string& key){
        if(!key.empty()){source="环境变量";return {};}
        try{if(Store(root).read(&key))source="本地加密凭据";}
        catch(...){return "已保存凭据不可读，请检查权限或用 /auth clear 清除后重新设置。\n";}
        return {};
    }
    string status()const{
        string result="当前来源 "+source+" · 本地";
        try{return result+(Store(root).read()?"已加密保存\n":"未保存\n");}
        catch(...){return result+"凭据不可读\n";}
    }
    string set(string& key,string input,bool persist){
        if(!valid(input))return "密钥格式无效，未更改。\n";
        key=std::move(input);source="临时输入";
        if(!persist)return "已临时设置，未更改本地凭据。\n";
        try{Store(root).save(key);source="本地加密凭据";return "已为当前 Windows 用户加密保存密钥。\n";}
        catch(...){return "密钥保存失败，仅本次可用。原凭据未覆盖，请检查权限或先 /auth clear。\n";}
    }
    string clear(string& key){
        SecureZeroMemory(key.data(),key.size());key.clear();source="未设置";
        try{Store(root).clear();return "已清除当前与本地密钥，外部环境变量不受影响。\n";}
        catch(...){return "已清除当前密钥，本地清除失败，请检查权限。\n";}
    }
};
}
