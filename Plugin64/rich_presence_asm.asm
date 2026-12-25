EXTERN	richPresenceSetHook	:	PROC

.CODE

; Replaces the 12-byte ISteamFriends::SetRichPresence callsite in EU4 v1.37:
;   r12 = ISteamFriends* (this)
;   rdi = const char* pchKey (already mapped "#status" -> "steam_display")
;   rbx = std::_Tree_node* where [rbx + 40h] is the raw EU4 ParadoxTextObject value
;   r15 = orig ISteamFriends::SetRichPresence function pointer
richPresenceProc1V137 PROC
	mov		rcx, r12;
	mov		rdx, rdi;
	lea		r8, [rbx + 40h];
	mov		r9, r15;
	jmp		richPresenceSetHook;
richPresenceProc1V137 ENDP

;-------------------------------------------;
END
