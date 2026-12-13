# Generate SPIR-V binary for OpColorAttachmentReadEXT (SPV_EXT_shader_tile_image)
# and dual-source blend fragment shader, then emit C include files.
import struct

def str_words(s):
    b = s.encode('utf-8') + b'\x00'
    while len(b) % 4 != 0:
        b += b'\x00'
    return list(struct.unpack(f'<{len(b)//4}I', b))

def op(opcode, *operands):
    return [(len(operands) + 1) << 16 | opcode] + list(operands)

def make_tile_read_spv():
    # SPIR-V 1.6 (Vulkan 1.3)
    # OpCapability Shader (1), OpCapability TileImageColorReadAccessEXT (4166)
    # OpExtension "SPV_EXT_shader_tile_image"
    # OpMemoryModel Logical (0) GLSL450 (1)
    # %main = 1, %outColor = 2, %att0 = 3, %pc = 4
    w = [0x07230203, 0x00010600, 0x00000000, 32, 0]
    w += op(17, 1)              # OpCapability Shader
    w += op(17, 4166)           # OpCapability TileImageColorReadAccessEXT
    w += op(10, *str_words("SPV_EXT_shader_tile_image"))  # OpExtension
    w += op(14, 0, 1)           # OpMemoryModel Logical GLSL450
    w += op(15, 4, 1, *str_words("main"), 2, 3, 4)  # OpEntryPoint Fragment %1 "main" %2 %3 %4
    w += op(16, 1, 7)           # OpExecutionMode %1 OriginUpperLeft
    # Decorations
    w += op(71, 2, 30, 0)       # OpDecorate %outColor Location 0
    w += op(71, 3, 30, 0)       # OpDecorate %att0 Location 0
    w += op(72, 14, 0, 35, 0)   # OpMemberDecorate %PC 0 Offset 0
    w += op(72, 14, 1, 35, 16)  # OpMemberDecorate %PC 1 Offset 16
    w += op(72, 14, 2, 35, 32)  # OpMemberDecorate %PC 2 Offset 32
    w += op(72, 14, 3, 35, 40)  # OpMemberDecorate %PC 3 Offset 40
    w += op(72, 14, 4, 35, 44)  # OpMemberDecorate %PC 4 Offset 44
    w += op(71, 14, 2)          # OpDecorate %PC Block
    # Types
    w += op(19, 10)             # %10 = OpTypeVoid
    w += op(33, 11, 10)         # %11 = OpTypeFunction %10
    w += op(22, 12, 32)         # %12 = OpTypeFloat 32
    w += op(21, 13, 32, 1)      # %13 = OpTypeInt 32 1
    w += op(23, 15, 12, 2)      # %15 = OpTypeVector %12 2
    w += op(23, 16, 12, 4)      # %16 = OpTypeVector %12 4
    w += op(30, 14, 16, 16, 15, 13, 13)  # %14 = OpTypeStruct %v4 %v4 %v2 %i %i
    w += op(32, 17, 9, 14)      # %17 = OpTypePointer PushConstant(9) %PC
    w += op(59, 17, 4, 9)       # %4 = OpVariable %17 PushConstant
    w += op(32, 18, 9, 16)      # %18 = OpTypePointer PushConstant %v4
    w += op(32, 19, 3, 16)      # %19 = OpTypePointer Output(3) %v4
    w += op(59, 19, 2, 3)       # %2 = OpVariable %19 Output
    # %20 = OpTypeImage %float TileImageDataEXT(4173) 0 0 0 2 Unknown(0)
    w += op(25, 20, 12, 4173, 0, 0, 0, 2, 0)
    # %21 = OpTypePointer TileImageEXT(4172) %20
    w += op(32, 21, 4172, 20)
    # %3 = OpVariable %21 TileImageEXT(4172)
    w += op(59, 21, 3, 4172)
    # %22 = OpConstant %int 1
    w += op(43, 13, 22, 1)
    # Function %1
    w += op(54, 10, 1, 0, 11)   # OpFunction %void %main None %func
    w += op(248, 23)            # %23 = OpLabel
    w += op(61, 20, 24, 3)      # %24 = OpLoad %tile_img %att0
    w += op(4160, 16, 25, 24)   # %25 = OpColorAttachmentReadEXT %v4float %24
    w += op(65, 18, 26, 4, 22)  # %26 = OpAccessChain %ptr_pc_v4 %pc %int_1
    w += op(61, 16, 27, 26)     # %27 = OpLoad %v4float %26
    w += op(129, 16, 28, 25, 27)# %28 = OpFAdd %v4float %25 %27
    w += op(62, 2, 28)          # OpStore %outColor %28
    w += op(253)                # OpReturn
    w += op(56)                 # OpFunctionEnd
    return w

words = make_tile_read_spv()
with open('work/diag/wsi-regression/tile_read_frag.spv.inc', 'w') as f:
    f.write('{' + ','.join(f'0x{x:08x}' for x in words) + '}\n')
print(f'Emitted tile_read_frag.spv.inc ({len(words)} words)')
