; library member that nothing references: must not be linked
	NAME	EXTRA
	PUBLIC	UNUSED
?PR?EXTRA	SEGMENT	CODE
	RSEG	?PR?EXTRA
UNUSED:	MOV	A,#0EEH
	RET
	END
