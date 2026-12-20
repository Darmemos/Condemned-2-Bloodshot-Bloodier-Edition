#pragma once
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace saved_login {
namespace fs = std::filesystem;
inline fs::path file() {
  PWSTR root = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &root))) return {};
  fs::path p(root);
  CoTaskMemFree(root);
  return p / L"BloodshotMP" / L"rexliveless-v1.bin";
}
inline bool save(const fs::path& p, const std::string& value) {
  if (p.empty() || value.empty() || value.size()>32768) return false;
  std::error_code ec;
  fs::create_directories(p.parent_path(),ec);
  if (ec) return false;
  DATA_BLOB src{DWORD(value.size()),(BYTE*)value.data()}, out{};
  if (!CryptProtectData(&src,L"Bloodshot MP RexLiveless",nullptr,nullptr,nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN,&out)) return false;
  auto tmp = p;
  tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
  std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
  f.write((const char*)out.pbData,out.cbData);
  f.close();
  LocalFree(out.pbData);
  if (f && MoveFileExW(tmp.c_str(),p.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
  fs::remove(tmp,ec);
  return false;
}
inline std::string load(const fs::path& p) {
  std::error_code ec;
  auto n=fs::file_size(p,ec);
  if (ec || !n || n>65536) return {};
  std::vector<BYTE> buf(n);
  std::ifstream f(p,std::ios::binary);
  if (!f.read((char*)buf.data(),n)) return {};
  DATA_BLOB src{DWORD(n),buf.data()}, out{};
  if (!CryptUnprotectData(&src,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)) return {};
  std::string value((const char*)out.pbData,out.cbData);
  SecureZeroMemory(out.pbData,out.cbData);
  LocalFree(out.pbData);
  return value;
}
inline void clear(const fs::path& p) {
  std::error_code ec;
  fs::remove(p,ec);
}
}

#else
#include <filesystem>
#include <string>
namespace saved_login {
inline std::filesystem::path file() { return {}; }
inline bool save(const std::filesystem::path&, const std::string&) { return false; }
inline std::string load(const std::filesystem::path&) { return {}; }
inline void clear(const std::filesystem::path&) {}
}
#endif
