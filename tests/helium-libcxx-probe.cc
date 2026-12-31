// Genuine upstream libc++ headers, not the bootstrap SDK's <new>.
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>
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
    return 0;
}
