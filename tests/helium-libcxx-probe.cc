// Genuine upstream libc++ headers, not the bootstrap SDK's <new>.
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <string>
#include <utility>
#include <limits>
#include <charconv>
#include <vector>

extern "C" int ninja_libcxx_probe(){
    volatile int input=7;
    std::array<int,5> a{input,2,9,1,4};
    std::span<int> s(a);
    std::optional<int> o(s[0]);
    std::vector<int> v(s.begin(),s.end());
    v.reserve(32);
    v.push_back(*o);
    v.erase(v.begin()+1);
    std::sort(v.data(),v.data()+v.size());
    if(v.size()!=5||v[0]!=1||v[1]!=4||v[2]!=7||v[3]!=7||v[4]!=9)return 41;
    std::string_view name("Ninja-OS");
    if(name.substr(0,5)!="Ninja"||!name.ends_with("OS"))return 42;
    o.reset();
    if(o.has_value())return 43;
    // Exercise heap growth, overlapping mutation, copy/move and embedded NUL.
    std::string astring("Ninja");
    astring.reserve(512);
    astring.append(256, 'x');
    astring.replace(0, 5, "Helium");
    if(astring.size()!=262 || astring.substr(0,6)!="Helium")return 45;
    std::string copy=astring;
    copy.erase(6, 250);
    copy.insert(6, copy.data(), 6);
    if(copy!="HeliumHeliumxxxxxx" || astring.size()!=262)return 46;
    std::string moved=std::move(copy);
    moved.push_back('\0');
    moved.append("tail");
    if(moved.size()!=23 || moved[18]!='\0' || moved.find("tail")!=19 ||
       moved.c_str()[23]!='\0')return 47;
    moved.resize(4097,'z');
    if(moved.size()!=4097 || moved.back()!='z' || moved.c_str()[4097]!='\0')return 48;
    moved.clear();
    if(!moved.empty() || moved.c_str()[0]!='\0')return 49;
    // These call the pinned upstream string.cpp, not a local formatter.
    volatile long long minimum=std::numeric_limits<long long>::min();
    volatile unsigned long long maximum=std::numeric_limits<unsigned long long>::max();
    if(std::to_string(minimum)!="-9223372036854775808" ||
       std::to_string(maximum)!="18446744073709551615")return 50;
    const char decimal[]="18446744073709551615";
    unsigned long long parsed=0;
    auto result=std::from_chars(decimal,decimal+20,parsed);
    if(result.ec!=std::errc{} || result.ptr!=decimal+20 || parsed!=maximum)return 51;
    return 0;
}
