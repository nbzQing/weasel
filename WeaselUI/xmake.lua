target("WeaselUI")
  set_kind("static")
  set_languages("c++20")
  add_files("./*.cpp")
  add_cxflags("/openmp")  -- Enable OpenMP for parallel processing

