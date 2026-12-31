loc_26F07A66,1,;push ebp ; native-synth: the MP3 polyphase window is runtime/bl_dsp.c|call bl_mssmp3_Synth $|POP tmp1|tcall tmp1|endp|proc mssmp3_SynthOrig global c_mssmp3_SynthOrig|PUSH ebp
loc_26F05AD0,1,;push ecx ; mp3-thread: runtime/bl_mp3.c|call bl_mssmp3_Decode $|POP tmp1|tcall tmp1|endp|proc mssmp3_DecodeOrig global c_mssmp3_DecodeOrig|PUSH ecx
loc_26F05AA0,1,;push esi ; mp3-thread|call bl_mssmp3_Close $|POP tmp1|tcall tmp1|endp|proc mssmp3_CloseOrig global c_mssmp3_CloseOrig|PUSH esi
loc_26F05BC0,4,;mov edx, dword ptr [esp + 4] ; mp3-thread|call bl_mssmp3_Seek $|POP tmp1|tcall tmp1|endp|proc mssmp3_SeekOrig global c_mssmp3_SeekOrig|add tmpadr, esp, 4|load edx, tmpadr, 1
