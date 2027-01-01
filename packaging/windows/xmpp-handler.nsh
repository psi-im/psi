; Advertise an application-specific handler without replacing the user's default.
!ifdef PSI_PLUS
  !define XMPP_PROGID "PsiPlus.XMPP"
!else
  !define XMPP_PROGID "Psi.XMPP"
!endif
!define XMPP_CLASS "Software\Classes\${XMPP_PROGID}"
!define XMPP_CAPS "${APP_REGKEY}\Capabilities"

!macro RegisterXmpp ROOT EXECUTABLE
  WriteRegStr ${ROOT} "${XMPP_CLASS}" "" "URL:${APP_NAME} XMPP"
  WriteRegStr ${ROOT} "${XMPP_CLASS}" "URL Protocol" ""
  WriteRegStr ${ROOT} "${XMPP_CLASS}\DefaultIcon" "" '"$INSTDIR\${EXECUTABLE}",0'
  WriteRegStr ${ROOT} "${XMPP_CLASS}\shell\open\command" "" '"$INSTDIR\${EXECUTABLE}" --uri="%1"'
  WriteRegStr ${ROOT} "${XMPP_CAPS}" "ApplicationName" "${APP_NAME}"
  WriteRegStr ${ROOT} "${XMPP_CAPS}" "ApplicationDescription" "${APP_NAME} XMPP client"
  WriteRegStr ${ROOT} "${XMPP_CAPS}\URLAssociations" "xmpp" "${XMPP_PROGID}"
  WriteRegStr ${ROOT} "Software\RegisteredApplications" "${APP_NAME}" "${XMPP_CAPS}"
!macroend

!macro UnregisterXmpp ROOT EXECUTABLE
  ReadRegStr $0 ${ROOT} "${XMPP_CLASS}\shell\open\command" ""
  ${If} $0 == '"$INSTDIR\${EXECUTABLE}" --uri="%1"'
    DeleteRegKey ${ROOT} "${XMPP_CLASS}"
    DeleteRegValue ${ROOT} "Software\RegisteredApplications" "${APP_NAME}"
  ${EndIf}
!macroend
