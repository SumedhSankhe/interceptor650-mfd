idf_component_register(SRCS main.c REQUIRES driver esp_driver_gptimer esp_timer)
if(FIXED)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE FIXED=1)
endif()
