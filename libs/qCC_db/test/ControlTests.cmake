# Controls of the tests (#274): a control is a run of one test function against a look-alike that has the fault that
# the function names. The run must fail, with the message of the check that names the fault. A check that cannot
# fail gives a failed control.
#
# cc_add_control_test( <name> <program target> <function> <control> <message regex> [DATA_TAG <row>] [SERIAL]
#                      [SCRIPT_TEXT <regex>] [XPASS] )
#   Adds the test <name>: it runs <function> of <program> with CC_TEST_CONTROL=<control> (TestControl.h reads it),
#   through CheckTestFailsAt.cmake. No product code has a part in a control: the look-alike is test code.
#   DATA_TAG: the data row to run. SERIAL: for a program that shows a window on the screen.
#   XPASS: the failure of the control is an unexpected pass (an XPASS line of QTest), not a FAIL! line: for a
#   function that takes the failure of its subject with QEXPECT_FAIL. With no XPASS, an XPASS line fails the control.
#   SCRIPT_TEXT: for a test of CheckTestFailsAt.cmake itself: the test passes when the script prints this text
#   (its refusal of a function that passes, or of a failure with another message).
#   A test that is skipped (no GL context) gives a skipped control, never a failed one: every test that this
#   function adds has the SKIP_REGULAR_EXPRESSION of the "skipped too" text of the script.

set( CC_CHECK_TEST_FAILS_AT "${CMAKE_CURRENT_LIST_DIR}/CheckTestFailsAt.cmake" )
# The text of CheckTestFailsAt.cmake for a test that is skipped (a regex; cmake can break the line at a space)
set( CC_CONTROL_SKIPPED_TEXT "the[ \r\n]+control[ \r\n]+is[ \r\n]+skipped[ \r\n]+too" )

function( cc_add_control_test name program function control message )
    cmake_parse_arguments( ARG "SERIAL;XPASS" "DATA_TAG;SCRIPT_TEXT" "" ${ARGN} )
    set( expectXPass 0 )
    if( ARG_XPASS )
        set( expectXPass 1 )
    endif()
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DTEST_PROGRAM=$<TARGET_FILE:${program}>
            -DFUNCTION=${function}
            "-DMESSAGE=${message}"
            "-DDATA_TAG=${ARG_DATA_TAG}"
            -DEXPECT_XPASS=${expectXPass}
            -P ${CC_CHECK_TEST_FAILS_AT}
    )
    set_tests_properties( ${name} PROPERTIES
        ENVIRONMENT "CC_TEST_CONTROL=${control}"
        SKIP_REGULAR_EXPRESSION "${CC_CONTROL_SKIPPED_TEXT}"
    )
    if( ARG_SCRIPT_TEXT )
        set_tests_properties( ${name} PROPERTIES PASS_REGULAR_EXPRESSION "${ARG_SCRIPT_TEXT}" )
    endif()
    if( ARG_SERIAL )
        set_tests_properties( ${name} PROPERTIES RUN_SERIAL TRUE )
    endif()
endfunction()
