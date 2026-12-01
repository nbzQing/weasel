target("WeaselUI")
  set_kind("static")
  add_files("./*.cpp|NativeCandidateAcrylic.cpp")
  add_files("./NativeCandidateAcrylic.cpp", {languages = "c++20"})
  add_cxflags("/openmp")  -- Enable OpenMP for parallel processing

