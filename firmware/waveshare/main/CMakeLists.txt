idf_component_register(SRCS "panel.c" "dashboard.cpp" "mock_dashboard.cpp" "mfd_132.c" "mfd_76.c" "mfd_67.c" "mfd_43.c" "dial_101.c" "dial_66.c" "dial_59.c" "dial_40.c" INCLUDE_DIRS "." "../../include" "../../../simulator")

if(MFD_ENDURANCE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_ENDURANCE=1)
endif()
