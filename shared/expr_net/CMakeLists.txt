# expression model as integer C (expr_net) plus its pre/post-processing
# (expr_preproc). XIAO component only - the Pico never runs the model.
# the model header with the default margins lives with the export.
if(ESP_PLATFORM)
    idf_component_register(
        SRCS "src/expr_net.c" "src/expr_net_data.c"
             "../expr_preproc/src/expr_preproc.c"
        INCLUDE_DIRS "include" "../expr_preproc/include"
                     "../../tools/expression/export")
    target_compile_options(${COMPONENT_LIB} PRIVATE
        -O2 -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion)
endif()
