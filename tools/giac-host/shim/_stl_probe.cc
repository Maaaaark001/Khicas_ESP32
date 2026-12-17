#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <sstream>
#include <complex>
#include <unordered_map>
#include <limits>
#include <iostream>
int f(){ std::vector<int> v{1,2}; std::map<int,std::string> m; std::unordered_map<int,int> u;
  std::ostringstream o; o << v.size(); return (int)m.size() + (int)u.size(); }
