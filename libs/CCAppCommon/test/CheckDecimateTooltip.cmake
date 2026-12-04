# Fails unless the decimateMeshBox and decimateCloudBox check boxes in displaySettingsDlg.ui hold the
# expected text in their toolTip, statusTip and whatsThis properties (ticket #3; text of #198: a moving frame of an
# entity held on the GPU draws at most the number of the setting).
# Run: cmake -DUI_FILE=<path to displaySettingsDlg.ui> -P CheckDecimateTooltip.cmake

if( NOT DEFINED UI_FILE )
	message( FATAL_ERROR "UI_FILE is not set" )
endif()

set( EXPECTED_TEXT_decimateMeshBox "Automatically decimate big meshes when moved. Meshes held on the GPU draw up to this number of triangles." )
set( EXPECTED_TEXT_decimateCloudBox "Automatically decimate big point clouds when moved. Clouds held on the GPU draw up to this number of points." )

file( READ "${UI_FILE}" UI_CONTENT )

set( FAILED FALSE )
foreach( WIDGET_NAME decimateMeshBox decimateCloudBox )
	set( EXPECTED_TEXT "${EXPECTED_TEXT_${WIDGET_NAME}}" )

	# The widget block starts at the widget and ends at its first </widget>
	string( FIND "${UI_CONTENT}" "name=\"${WIDGET_NAME}\"" WIDGET_START )
	if( WIDGET_START EQUAL -1 )
		message( FATAL_ERROR "${WIDGET_NAME} not found in ${UI_FILE}" )
	endif()
	string( SUBSTRING "${UI_CONTENT}" ${WIDGET_START} -1 WIDGET_TAIL )
	string( FIND "${WIDGET_TAIL}" "</widget>" WIDGET_END )
	string( SUBSTRING "${WIDGET_TAIL}" 0 ${WIDGET_END} WIDGET_BLOCK )

	# Whitespace between tags does not matter
	string( REGEX REPLACE "[ \t\r\n]+" " " WIDGET_FLAT "${WIDGET_BLOCK}" )

	foreach( PROPERTY_NAME toolTip statusTip whatsThis )
		string( FIND "${WIDGET_FLAT}" "<property name=\"${PROPERTY_NAME}\"> <string>${EXPECTED_TEXT}</string>" FOUND )
		if( FOUND EQUAL -1 )
			message( SEND_ERROR "${WIDGET_NAME} ${PROPERTY_NAME} does not hold: ${EXPECTED_TEXT}" )
			set( FAILED TRUE )
		endif()
	endforeach()
endforeach()

if( FAILED )
	message( FATAL_ERROR "CheckDecimateTooltip failed" )
endif()
message( STATUS "CheckDecimateTooltip passed" )
