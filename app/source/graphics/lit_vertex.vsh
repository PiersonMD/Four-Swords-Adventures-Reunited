; $MODE = "UniformRegister"
; $UNIFORM_VARS[0].name = "model"
; $UNIFORM_VARS[0].type = "float4"
; $UNIFORM_VARS[0].count = 248
; $UNIFORM_VARS[0].offset = 16
; $UNIFORM_VARS[0].block = -1
; $ATTRIB_VARS[0].name = "position"
; $ATTRIB_VARS[0].type = "float4"
; $ATTRIB_VARS[0].location = 0
; $ATTRIB_VARS[1].name = "color0"
; $ATTRIB_VARS[1].type = "float4"
; $ATTRIB_VARS[1].location = 1
; $ATTRIB_VARS[2].name = "color1"
; $ATTRIB_VARS[2].type = "float4"
; $ATTRIB_VARS[2].location = 2
; $ATTRIB_VARS[3].name = "tex0"
; $ATTRIB_VARS[3].type = "float4"
; $ATTRIB_VARS[3].location = 3
; $ATTRIB_VARS[4].name = "tex1"
; $ATTRIB_VARS[4].type = "float4"
; $ATTRIB_VARS[4].location = 4
; $ATTRIB_VARS[5].name = "tex2"
; $ATTRIB_VARS[5].type = "float4"
; $ATTRIB_VARS[5].location = 5
; $ATTRIB_VARS[6].name = "tex3"
; $ATTRIB_VARS[6].type = "float4"
; $ATTRIB_VARS[6].location = 6
; $ATTRIB_VARS[7].name = "tex4"
; $ATTRIB_VARS[7].type = "float4"
; $ATTRIB_VARS[7].location = 7
; $ATTRIB_VARS[8].name = "tex5"
; $ATTRIB_VARS[8].type = "float4"
; $ATTRIB_VARS[8].location = 8
; $ATTRIB_VARS[9].name = "tex6"
; $ATTRIB_VARS[9].type = "float4"
; $ATTRIB_VARS[9].location = 9
; $ATTRIB_VARS[10].name = "tex7"
; $ATTRIB_VARS[10].type = "float4"
; $ATTRIB_VARS[10].location = 10
; $SPI_VS_OUT_CONFIG.VS_EXPORT_COUNT = 9
; $NUM_SPI_VS_OUT_ID = 3
; $SPI_VS_OUT_ID[0].SEMANTIC_0 = 0
; $SPI_VS_OUT_ID[0].SEMANTIC_1 = 1
; $SPI_VS_OUT_ID[0].SEMANTIC_2 = 2
; $SPI_VS_OUT_ID[0].SEMANTIC_3 = 3
; $SPI_VS_OUT_ID[1].SEMANTIC_0 = 4
; $SPI_VS_OUT_ID[1].SEMANTIC_1 = 5
; $SPI_VS_OUT_ID[1].SEMANTIC_2 = 6
; $SPI_VS_OUT_ID[1].SEMANTIC_3 = 7
; $SPI_VS_OUT_ID[2].SEMANTIC_0 = 8
; $SPI_VS_OUT_ID[2].SEMANTIC_1 = 9

00 CALL_FS NO_BARRIER
01 ALU: ADDR(32) CNT(109)
      0  x: MOVA_FLOOR ____, R1.w
      1  x: DOT4 R0.x, R1.x, C12[AR.x].x
         y: DOT4 ____, R1.y, C12[AR.x].y
         z: DOT4 ____, R1.z, C12[AR.x].z
         w: DOT4 ____, 1.0f, C12[AR.x].w
      2  x: DOT4 ____, R1.x, C13[AR.x].x
         y: DOT4 R0.y, R1.y, C13[AR.x].y
         z: DOT4 ____, R1.z, C13[AR.x].z
         w: DOT4 ____, 1.0f, C13[AR.x].w
      3  x: DOT4 ____, R1.x, C14[AR.x].x
         y: DOT4 ____, R1.y, C14[AR.x].y
         z: DOT4 R0.z, R1.z, C14[AR.x].z
         w: DOT4 ____, 1.0f, C14[AR.x].w
      4  x: DOT4 ____, R1.x, C15[AR.x].x
         y: DOT4 ____, R1.y, C15[AR.x].y
         z: DOT4 ____, R1.z, C15[AR.x].z
         w: DOT4 R0.w, 1.0f, C15[AR.x].w
      5  x: DOT4 R12.x, R1.x, C16[AR.x].x
         y: DOT4 ____, R1.y, C16[AR.x].y
         z: DOT4 ____, R1.z, C16[AR.x].z
         w: DOT4 ____, 1.0f, C16[AR.x].w
      6  x: DOT4 ____, R1.x, C17[AR.x].x
         y: DOT4 R12.y, R1.y, C17[AR.x].y
         z: DOT4 ____, R1.z, C17[AR.x].z
         w: DOT4 ____, 1.0f, C17[AR.x].w
      7  x: DOT4 ____, R1.x, C18[AR.x].x
         y: DOT4 ____, R1.y, C18[AR.x].y
         z: DOT4 R12.z, R1.z, C18[AR.x].z
         w: DOT4 ____, 1.0f, C18[AR.x].w
      8  x: DOT4 R13.x, R3.x, C19[AR.x].x
         y: DOT4 ____, R3.y, C19[AR.x].y
         z: DOT4 ____, R3.z, C19[AR.x].z
         w: DOT4 ____, 0.0f, 0.0f
      9  x: DOT4 ____, R3.x, C20[AR.x].x
         y: DOT4 R13.y, R3.y, C20[AR.x].y
         z: DOT4 ____, R3.z, C20[AR.x].z
         w: DOT4 ____, 0.0f, 0.0f
      10 x: DOT4 ____, R3.x, C21[AR.x].x
         y: DOT4 ____, R3.y, C21[AR.x].y
         z: DOT4 R13.z, R3.z, C21[AR.x].z
         w: DOT4 ____, 0.0f, 0.0f
      11 x: DOT4 ____, R13.x, R13.x
         y: DOT4 ____, R13.y, R13.y
         z: DOT4 ____, R13.z, R13.z
         w: DOT4 R13.w, 0.0f, 0.0f
      12 w: MAX R13.w, R13.w, 0.00000000000000000001f
      13 t: RECIPSQRT_IEEE R13.w, R13.w
      14 x: MUL R13.x, R13.x, R13.w
         y: MUL R13.y, R13.y, R13.w
         z: MUL R13.z, R13.z, R13.w
      15 x: ADD R14.x, C7.x, -R12.x
         y: ADD R14.y, C7.y, -R12.y
         z: ADD R14.z, C7.z, -R12.z
      16 x: DOT4 ____, R14.x, R14.x
         y: DOT4 ____, R14.y, R14.y
         z: DOT4 ____, R14.z, R14.z
         w: DOT4 R14.w, 0.0f, 0.0f
      17 w: MAX R15.w, R14.w, 0.00000000000000000001f
      18 t: RECIPSQRT_IEEE R15.w, R15.w
      19 x: MUL R14.x, R14.x, R15.w
         y: MUL R14.y, R14.y, R15.w
         z: MUL R14.z, R14.z, R15.w
      20 x: MUL R15.x, R14.w, R15.w
      21 x: DOT4 ____, R14.x, R13.x
         y: DOT4 R15.y, R14.y, R13.y
         z: DOT4 ____, R14.z, R13.z
         w: DOT4 ____, 0.0f, 0.0f
      22 x: DOT4 ____, R14.x, C8.x
         y: DOT4 ____, R14.y, C8.y
         z: DOT4 R15.z, R14.z, C8.z
         w: DOT4 ____, 0.0f, 0.0f
      23 y: MAX R15.y, R15.y, 0.0f
         z: MAX R15.z, R15.z, 0.0f
      24 w: MULADD R12.w, R15.z, C9.z, C9.y
      25 w: MULADD R12.w, R12.w, R15.z, C9.x
      26 x: MUL R12.x, R14.w, C10.z
      27 x: MULADD R12.x, R15.x, C10.y, R12.x
      28 x: ADD R12.x, R12.x, C10.x
      29 x: MAX R12.x, R12.x, 0.00000000000000000001f
      30 t: RECIP_IEEE R12.x, R12.x
      31 x: MUL R12.x, R12.x, R12.w
      32 x: MAX R12.x, R12.x, 0.0f
      33 x: MUL R12.x, R12.x, R15.y
      34 x: MUL R13.x, R12.x, C6.x
         y: MUL R13.y, R12.x, C6.y
         z: MUL R13.z, R12.x, C6.z
      35 x: ADD R13.x, R13.x, C5.x CLAMP
         y: ADD R13.y, R13.y, C5.y CLAMP
         z: ADD R13.z, R13.z, C5.z CLAMP
      36 x: MUL R2.x, R2.x, C11.x
         y: MUL R2.y, R2.y, C11.x
         z: MUL R2.z, R2.z, C11.x
         w: MUL R2.w, R2.w, C11.y
      37 x: ADD R2.x, R2.x, C4.x
         y: ADD R2.y, R2.y, C4.y
         z: ADD R2.z, R2.z, C4.z
         w: ADD R2.w, R2.w, C4.w
      38 x: MUL R2.x, R2.x, R13.x
         y: MUL R2.y, R2.y, R13.y
         z: MUL R2.z, R2.z, R13.z
      39 x: MULADD R4.x, R2.x, C11.z, R4.x
         y: MULADD R4.y, R2.y, C11.z, R4.y
         z: ADD R4.z, R4.z, C11.z
      40 x: MULADD R5.x, R2.x, C11.w, R5.x
         y: MULADD R5.y, R2.y, C11.w, R5.y
         z: ADD R5.z, R5.z, C11.w
02 EXP_DONE: POS0, R0
03 EXP: PARAM0, R2 NO_BARRIER
04 EXP: PARAM1, R2 NO_BARRIER
05 EXP: PARAM2, R4 NO_BARRIER
06 EXP: PARAM3, R5 NO_BARRIER
07 EXP: PARAM4, R6 NO_BARRIER
08 EXP: PARAM5, R7 NO_BARRIER
09 EXP: PARAM6, R8 NO_BARRIER
10 EXP: PARAM7, R9 NO_BARRIER
11 EXP: PARAM8, R10 NO_BARRIER
12 EXP_DONE: PARAM9, R11 NO_BARRIER
END_OF_PROGRAM
