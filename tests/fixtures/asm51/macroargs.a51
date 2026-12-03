; Macro parameters (ASEM-51 semantics): inside quotes only after '&',
; a <...> argument keeps its commas, '&' joins a parameter to text.
EMIT MACRO VALUE,W
 DB 'VALUE',VALUE
 DB 'X&VALUE', 'VALUE&Y', 'A&VALUE&B'
 DB W
 MOV A,#VALUE&H
 ENDM
 ORG 0
 EMIT 65, <1,2,3>
 EMIT 66, 9
 END
