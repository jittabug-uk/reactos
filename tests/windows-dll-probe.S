/* Genuine PE DLL export, a test fixture, not a Windows API implementation. */
.text
.global NinjaProbeAdd
NinjaProbeAdd:
    lea (%rcx,%rdx),%eax
    ret
