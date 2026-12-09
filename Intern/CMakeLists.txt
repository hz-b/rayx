cmake_minimum_required(VERSION 3.25 FATAL_ERROR)

# -----------------------

# ---- Enable languages that we need ----
if(alpaka_ACC_GPU_CUDA_ENABLE)
    enable_language(CUDA)
endif()

# -----------------------

# ---- Subdirectories ----
add_subdirectory(rayx-core)

# ------------------------
