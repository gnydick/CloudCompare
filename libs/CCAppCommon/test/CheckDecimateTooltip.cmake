# Fails unless the decimateMeshBox check box in displaySettingsDlg.ui holds the
# expected text in its toolTip, statusTip and whatsThis properties (ticket #3; text of task 15: one setting for both draw paths).
# Run: cmake -DUI_FILE=<path to displaySettingsDlg.ui> -P CheckDecimateTooltip.cmake

if( NOT DEFINED UI_FILE )
	message( FATAL_ERROR "UI_FILE is not set" )
endif()

set( EXPECTED_TEXT "Automatically decimate big meshes when moved. Meshes held on the GPU draw up to this number of triangles times a measured factor." )

file( READ "${UI_FILE}" UI_CONTENT )

# The widget block starts at the decimateMeshBox widget and ends at its first </widget>
string( FIND "${UI_CONTENT}" "name=\"decimateMeshBox\"" WIDGET_START )
if( WIDGET_START EQUAL -1 )
	message( FATAL_ERROR "decimateMeshBox not found in ${UI_FILE}" )
endif()
string( SUBSTRING "${UI_CONTENT}" ${WIDGET_START} -1 WIDGET_TAIL )
string( FIND "${WIDGET_TAIL}" "</widget>" WIDGET_END )
string( SUBSTRING "${WIDGET_TAIL}" 0 ${WIDGET_END} WIDGET_BLOCK )

# Whitespace between tags does not matter
string( REGEX REPLACE "[ \t\r\n]+" " " WIDGET_FLAT "${WIDGET_BLOCK}" )

set( FAILED FALSE )
foreach( PROPERTY_NAME toolTip statusTip whatsThis )
	string( FIND "${WIDGET_FLAT}" "<property name=\"${PROPERTY_NAME}\"> <string>${EXPECTED_TEXT}</string>" FOUND )
	if( FOUND EQUAL -1 )
		message( SEND_ERROR "decimateMeshBox ${PROPERTY_NAME} does not hold: ${EXPECTED_TEXT}" )
		set( FAILED TRUE )
	endif()
endforeach()

if( FAILED )
	message( FATAL_ERROR "CheckDecimateTooltip failed" )
endif()
message( STATUS "CheckDecimateTooltip passed" )
