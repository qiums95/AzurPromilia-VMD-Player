#pragma once
// ============================================================================
//  Dll/src/il2cpp/offsets.h  ·  1.0.0.30 的 RVA / 托管结构偏移表
//
//  全部数字来自 dumps/dump-1.0.0.30-late.cs，并用 GameAssembly.dll 的实际字节
//  校验过序言（见 tools/verify_rva.py 与 docs/01）。换版本时照着重新 grep：
//
//      Select-String dumps\dump-*.cs -Pattern 'public Void set_localRotation\('
//      → 上一行的 "// RVA: 0x....." 就是新值
//
//  序言字节只做“同不同一版”的烟测，不是唯一签名：命中即认为版本没挪，
//  失配就整体降级（不写骨骼、只报状态），绝不带着错的地址跑。
// ============================================================================

#include <cstdint>
#include <cstddef>

namespace rva {

inline constexpr const char* kDumpVersion = "1.0.0.30";

// ── 帧回调 ──────────────────────────────────────────────────────────────────
// Lens.Framework.UpdateSource::RunAfterLateUpdate  (dump:1072047, private static void)
inline constexpr uintptr_t kRunAfterLateUpdate = 0x67FC8F0;

// Runtime.Extension.UPlayerLoop::Dispatch          (AzurFramework，备用 tick)
inline constexpr uintptr_t kPlayerLoopDispatch = 0x68C1F20;

// ── UnityEngine.Transform（UnityEngine.CoreModule.dll）──────────────────────
inline constexpr uintptr_t kTransformGetPosition      = 0xD0112A0;  // dump:298745
inline constexpr uintptr_t kTransformSetPosition      = 0xD011AF0;  // dump:298753
inline constexpr uintptr_t kTransformGetRotation      = 0xD011410;  // dump:298801
inline constexpr uintptr_t kTransformSetRotation      = 0xD011C40;  // dump:298804
inline constexpr uintptr_t kTransformGetLocalPosition = 0xD010F70;  // dump:298756
inline constexpr uintptr_t kTransformSetLocalPosition = 0xD011850;  // dump:298759
inline constexpr uintptr_t kTransformGetLocalRotation = 0xD011010;  // dump:298807
inline constexpr uintptr_t kTransformSetLocalRotation = 0xD0118F0;  // dump:298810
inline constexpr uintptr_t kTransformGetParent        = 0xD00D330;  // dump:298831
inline constexpr uintptr_t kTransformGetChildCount    = 0xD010BB0;  // dump:299023
inline constexpr uintptr_t kTransformGetChild         = 0xD00D170;  // dump:299077
inline constexpr uintptr_t kTransformGetLocalToWorld  = 0xD011150;  // dump:298855
inline constexpr uintptr_t kTransformGetWorldToLocal  = 0xD011580;  // dump:298852

// ── SkinnedMeshRenderer / Mesh ──────────────────────────────────────────────
inline constexpr uintptr_t kSmrGetBones            = 0xCFC19D0;  // dump:286699
inline constexpr uintptr_t kSmrGetRootBone         = 0xCFC1A90;  // dump:286693
inline constexpr uintptr_t kSmrGetSharedMesh       = 0xCFC1AD0;  // dump:286705
inline constexpr uintptr_t kSmrSetBlendShapeWeight = 0xCFC1980;  // dump:286720
inline constexpr uintptr_t kSmrGetBlendShapeWeight = 0xCFC1760;  // dump:286717
inline constexpr uintptr_t kMeshGetBlendShapeCount = 0xCFB51E0;  // dump:287317
inline constexpr uintptr_t kMeshGetBlendShapeName  = 0xCFADF00;  // dump:287323
inline constexpr uintptr_t kMeshGetBindposes       = 0xCFB51A0;  // dump:287380

// ── Camera ──────────────────────────────────────────────────────────────────
inline constexpr uintptr_t kCameraGetMain        = 0x0CF78120;  // dump:276948
inline constexpr uintptr_t kCameraWorldToCamera  = 0x0CF78DB0;  // dump:276837
inline constexpr uintptr_t kCameraProjection     = 0x0CF785A0;  // dump:276843
inline constexpr uintptr_t kCameraSetFieldOfView = 0xCF79480;   // dump:276509

// ── GameObject / Component / Object ─────────────────────────────────────────
inline constexpr uintptr_t kGoGetComponentsInChildren = 0xCFE26D0;  // dump:295106 (Type,bool)
inline constexpr uintptr_t kComponentGetGameObject    = 0xCFDFA80;  // dump:294621
inline constexpr uintptr_t kObjectGetName             = 0xCFE9AC0;  // dump:296147 (UnityEngine.Object)

// ── Behaviour ───────────────────────────────────────────────────────────────
inline constexpr uintptr_t kBehaviourSetEnabled = 0xCFDE9D0;  // dump:294482
inline constexpr uintptr_t kBehaviourGetEnabled = 0xCFDE950;  // dump:294479

// ── Animator（UnityEngine.AnimationModule）──────────────────────────────────
inline constexpr uintptr_t kAnimatorGetSpeed = 0xCF5A4B0;  // dump:818469
inline constexpr uintptr_t kAnimatorSetSpeed = 0xCF5AF10;  // dump:818472

// ── 游戏侧：玩家待机行为（禁止待机动画用）──────────────────────────────────
// Lens.Gameplay.Modules.BigWorld.IdleBehaviorSystem（dump:1391296）
//   站桩计时到点 → DoPersonalAnim（dump:1391398）→ FSM.ChangeState(Personal=46)
// 全 binary 的 ChangeState / ForceChangeState / ChangeStateParallel 调用点里，
// 只有 DoPersonalAnim 这一处传 46，所以它是 Personal 状态的唯一入口。
// 实例方法、无参 → void (*)(void* self, const void* methodInfo)
inline constexpr uintptr_t kIdleBehaviorDoPersonalAnim = 0x1C00450; // dump:1391398

// ── 游戏侧：水印 UID（隐藏 UID 用）──────────────────────────────────────────
// Lens.Gameplay.UI.Watermark.ModuleNetworkInfoView（dump:1747402，MonoBehaviour）
//   m_txtUid @0x40（dump:1747415）—— 全 dump 只在这个类出现；
//   Awake 只做 transform.Find 取引用、不写文本，所以 UID 被写到屏上只有
//   RefreshUidText 这一个出口：Update（0x3528BF0）每 2 秒 → RefreshView
//   （0x3528880）→ RefreshUidText（0x35286C0）。
inline constexpr uintptr_t kRefreshUidText   = 0x35286C0;  // dump:1747455
inline constexpr uintptr_t kTxtUidOffset     = 0x40;       // dump:1747415

// TMPro.TMP_Text.set_text(String)（dump:585685）
// 虚拟方法，但 TextMeshProUGUI 没重写它，按 RVA 直调基类实现即可；
// 内部先比长度再比内容，同串会早退，重复设空串不会重建网格。
inline constexpr uintptr_t kTmpSetText       = 0xCEEA190;  // dump:585685

// UnityEngine.Object.op_Equality(Object, Object)（dump:296338）
// 原文用它判 m_txtUid，能识别 Unity 的「假空」（已销毁但托管引用还在）。
inline constexpr uintptr_t kObjectOpEquality = 0xCFE9B30;  // dump:296338

// ── 游戏侧：实体链（XC-lsxy 已实测可用）─────────────────────────────────────
inline constexpr uintptr_t kWorldProxyGetInstance = 0x20A3C50;
inline constexpr uintptr_t kWorldManagerOffset    = 0x10;
inline constexpr uintptr_t kEntityManagerOffset   = 0x78;
inline constexpr uintptr_t kEntityListOffset      = 0x88;
inline constexpr uintptr_t kListItemsOffset       = 0x10;
inline constexpr uintptr_t kListSizeOffset        = 0x18;
inline constexpr uintptr_t kHandleEntityOffset    = 0x10;
inline constexpr uintptr_t kEntityDataOffset      = 0x18;
inline constexpr uintptr_t kDataEntityId          = 0x130;
inline constexpr uintptr_t kDataCampType          = 0x134;
inline constexpr uintptr_t kDataEntityType        = 0x140;
inline constexpr uintptr_t kDataConfigName        = 0x150;
inline constexpr uintptr_t kDataTransform         = 0xA0;   // RelativeTransform
inline constexpr uintptr_t kRelativeTransformPtr  = 0x10;   // m_transform

// ── 游戏侧：角色边缘光（RimEffect）─────────────────────────────────────────
// Lens.Gameplay.Modules.BigWorld.AliveEntity.EnableRimLightEffect   (dump:1339536)
//   public void EnableRimLightEffect(bool enable, float fadeTime, float lightTime,
//                                    float blackTime, float minValue, float maxValue,
//                                    float power)
// 内部就是：new RimEffectArgs{6 个值} → Transmit(ETransmitType.RimEffect = 140)
//          → RenderSystem.OnTransmit → 存 6 个值（★仅当 !m_isRim，重发无效）
//          → OnUpdateRimEffect 每帧三角波 → 写 _RimLightColor/_RimLightStrength/_FresnelPow
// 颜色不在参数里：来自 RenderSystem.m_rimColor(+0x80)，由角色自身设定。
//
// 不进 kProbes：那张表的索引是按「从末尾倒数」算的（kIdle/kMagica/kUid 三组），
// 追加会把 static_assert 全部顶掉。本模块用自己的序言 + VerifyOne 单验。
inline constexpr uintptr_t kEnableRimLightEffect = 0x17D4490;  // dump:1339536
inline constexpr uint8_t   kEnableRimHead[12] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57,
                                                 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00};

// ── 游戏侧：描边（ChararcterOutLineArgs + OutlineGBuffer）───────────────────
// 链路（dump:1330110 / RenderSystem.OnTransmit case 0xA1）：
//   Entity.Transmit(ETransmitType.CharacterOutLine = 161, ChararcterOutLineArgs)
//     → RenderSystem 写 m_CharacterColorAdjust.outlineColor/outlineWidth
//       + CharacterColorAdjust.enabled = true
//       + 每个材质 SetShaderPassEnabled("OutlineGBuffer", true)
//   屏幕上要真看见还差两件（平时由 OutlineRenderEffect 在进战斗时做）：
//     OccludeOutlineRenderFeature.enable = true、renderer.renderingLayerMask |= 2
//
// 参数类字段（dump:1330110）
inline constexpr uintptr_t kOutlineArgsEnable = 0x18;   // Boolean isOpenOutLine
inline constexpr uintptr_t kOutlineArgsWidth  = 0x1C;   // Single  outlineWidth
inline constexpr uintptr_t kOutlineArgsColor  = 0x20;   // Color   outlineColor（4 float）

// ChararcterOutLineArgs..ctor：类按名字找到了、但 .ctor 查不到时的退路。
// 实例方法首参就是 this，可以直接当 void(self, methodInfo) 调。
inline constexpr uintptr_t kOutlineArgsCtor = 0x1755910;
inline constexpr uint8_t   kOutlineArgsCtorHead[12] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20,
                                                       0x80, 0x3D, 0xA9, 0x3A, 0xD7, 0x0F};

// Renderer.get/set_renderingLayerMask —— OutlineRenderEffect.AddOutline 内部调的就是这一对
inline constexpr uintptr_t kRendererGetRlm = 0xCFBB260;
inline constexpr uint8_t   kRendererGetRlmHead[12] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20,
                                                      0x48, 0x8B, 0x05, 0xEB, 0x09, 0x58};
inline constexpr uintptr_t kRendererSetRlm = 0xCFBBC40;
inline constexpr uint8_t   kRendererSetRlmHead[12] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57,
                                                      0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B};

// rendering_layer_mask_outline（OutlineRenderEffect 里的常量，值 2 = bit1）
inline constexpr uint32_t kRenderingLayerOutline = 2;

// Il2CppClass::static_fields 偏移。证据：EntityManager.get_MainPlayer 的实现是
//   return *(QWORD*)(*(QWORD*)(EntityManager_klass + 184) + 88);
// 184 = 0xB8（static_fields 块），88 = 0x58（<MainPlayer>k__BackingField）。
inline constexpr uintptr_t kIl2CppClassStaticFields = 0xB8;

// 虚表槽：Entity.Transmit / AliveEntity.Transmit。EnableRimLightEffect 内部就是
//   mov r9,[this] → mov rax,[r9+3A8h] → mov r9,[r9+3B0h] → call rax（edx=140）
// 描边走同一条，edx=161。槽位没法用序言校验，所以调用前用 il2cpp_method_get_name
// 确认这个 MethodInfo 真的叫 "Transmit"，对不上就不发。
inline constexpr uintptr_t kTransmitSlotFn = 0x3A8;
inline constexpr uintptr_t kTransmitSlotMi = 0x3B0;

// 描边要用到的两个 Transmit 类型值
inline constexpr int32_t kTransmitTypeRimEffect      = 140;
inline constexpr int32_t kTransmitTypeCharacterOutline = 161;

// ── MagicaCloth2（诊断探针用，1.0.0.30）─────────────────────────────────────
// MagicaCloth2.MagicaCloth（ClothBehaviour 子类）
inline constexpr uintptr_t kMagicaClothIsValid         = 0xB9B42F0; // dump:529293 IsValid()
inline constexpr uintptr_t kMagicaClothGetUsedTransform = 0xB9B40E0; // dump:529342 HashSet<Transform> GetUsedTransform()
inline constexpr uintptr_t kMagicaClothGetProcess      = 0xB9B4ED0; // dump:529285 get_Process()
// ClothProcess::IsState(int)  (dump:527065)
inline constexpr uintptr_t kClothProcessIsState        = 0xB99E710;
// 布料每帧推进的入口锚点：TimeManager.FrameUpdate()  (dump:532333)
// MagicaManager 的 PlayerLoop 委托链从这里进入布料模拟
inline constexpr uintptr_t kMagicaTimeManagerFrameUpdate = 0xB9E9840; // dump:532333

// MagicaCloth 实例字段偏移（dump:529248-529271，ClothBehaviour 头 0x28）
inline constexpr uintptr_t kClothMagicType      = 0x28;  // EMagicClothType {Cloth=0,Hair=1,Tail=2,Breast=3}
inline constexpr uintptr_t kClothSerializeData  = 0x30;
inline constexpr uintptr_t kClothSerializeData2 = 0x38;
inline constexpr uintptr_t kClothProcessField   = 0x40;  // ClothProcess process
// ClothProcess 字段偏移（dump:526883-526937）
inline constexpr uintptr_t kProcessStateFlag    = 0x20;  // BitField32
inline constexpr uintptr_t kProcessClothType    = 0x68;  // ClothType {MeshCloth=0,BoneCloth=1,BoneSpring=10}
inline constexpr uintptr_t kProcessColliderDict = 0x3A8; // Dictionary<ColliderComponent,int2>

// ── MagicaCloth2 全局配置（诊断用）──────────────────────────────────────────
// MagicaManager（静态类）
inline constexpr uintptr_t kMagicaGetUpdateLocation  = 0xB9CCE10; // dump:530434 GetUpdateLocation() -> UpdateLocation
inline constexpr uintptr_t kMagicaIsPlaying          = 0xB9CDBA0; // dump:530395 IsPlaying() -> bool
// MagicaCloth.GetSerializeData2() —— mov rax,[rcx+0x38];ret 字段直读（交叉验证 serializeData2@0x38）
inline constexpr uintptr_t kClothGetSerializeData2   = 0x15B8440; // dump:529327

// MagicaCloth 实例骨表（ClothSerializeData2，dump:527337-527344）：
//   serializeData2.initData      @0x10  ClothInitSerializeData
//   initData.customSkinningBoneRecords @0x30 List<TransformRecordSerializeData>
//   serializeData2.boneAttributeDict  @0x20  Dictionary<Transform, VertexAttribute>
inline constexpr uintptr_t kSd2InitData       = 0x10;
inline constexpr uintptr_t kSd2BoneAttrDict   = 0x20;
inline constexpr uintptr_t kInitDataBoneRecords = 0x30;

// ── MagicaCloth2 碰撞配置（1.0.0.30，dump:527245-527399 / 527541-527547）────
//   ClothSerializeData（dump:527245）
//     rootBones @0x38   updateMode @0x4C   animationPoseRatio @0x50
//     colliderCollisionConstraint @0xE0   selfCollisionConstraint @0xE8
//   SerializeData（dump:527778）
//     mode @0x10   friction @0x14   colliderList @0x18   collisionBones @0x20
//
//   ★ colliderList.Count 是"这条布料有没有碰撞"的唯一权威来源：
//     ColliderManager.Register（RVA 0xB9C7FB0）第一句就是
//         if (serializeData.colliderCollisionConstraint.ColliderLength <= 0) return;
//     ColliderLength 的实现是 *(list + 0x18)（RVA 0xB9BEE30，两条指令）。
//     列表为空 ⇒ 一个碰撞器都不注册 ⇒ 布料完全不参与碰撞。
inline constexpr uintptr_t kSdRootBones          = 0x38;  // List<Transform>
inline constexpr uintptr_t kSdUpdateMode         = 0x4C;  // {Normal=0,UnityPhysics=1,Unscaled=2,AnimatorLinkage=10}
inline constexpr uintptr_t kSdAnimPoseRatio      = 0x50;
inline constexpr uintptr_t kSdBlendWeight        = 0x94;
inline constexpr uintptr_t kSdColliderConstraint = 0xE0;  // SerializeData colliderCollisionConstraint
inline constexpr uintptr_t kSdSelfCollision      = 0xE8;  // SerializeData selfCollisionConstraint

inline constexpr uintptr_t kConstraintMode        = 0x10;  // Mode {None=0,Point=1,Edge=2}
inline constexpr uintptr_t kConstraintFriction    = 0x14;
inline constexpr uintptr_t kConstraintColliderList = 0x18; // List<ColliderComponent>
inline constexpr uintptr_t kConstraintCollisionBones = 0x20;

//   ColliderComponent（dump:527389）
inline constexpr uintptr_t kColliderCenter       = 0x28;  // Vector3
inline constexpr uintptr_t kColliderSize         = 0x34;  // Vector3（胶囊: 起始半径/末端半径/长度）
inline constexpr uintptr_t kColliderSymmetryMode = 0x40;
inline constexpr uintptr_t kColliderTeamIdSet    = 0x58;  // HashSet<Int32>，Count>0 = 已被 Team 收录
//   MagicaCapsuleCollider（dump:527541）
inline constexpr uintptr_t kCapsuleDirection     = 0x70;  // Direction 枚举
inline constexpr uintptr_t kCapsuleReverseDir    = 0x74;
inline constexpr uintptr_t kCapsuleRadiusSep     = 0x75;
inline constexpr uintptr_t kCapsuleAlignedCenter = 0x76;

// 容器布局（IL2CPP x64）
//   kListItemsOffset / kListSizeOffset 已在上面的实体链块里定义（List 通用布局），
//   这里只补 HashSet 和 Dictionary 的。
inline constexpr uintptr_t kHashSetCountOffset  = 0x20;  // HashSet<T>._count
// Dictionary<,>._count 跟 BCL 版本走：经典布局 0x20；CoreCLR 风格（多一个
// _fastModMultiplier）0x28。两个都读，跟 colliderListCount 对上的那个才是真的。
// 0x40 已被证伪 —— 那是 _keys/_values，惰性创建，恒 null，旧探针的 "0 碰撞器" 就来自这里。
inline constexpr uintptr_t kDictCountClassic    = 0x20;
inline constexpr uintptr_t kDictCountCoreClr    = 0x28;

// ── MagicaCloth2 参数运行时改写（1.0.0.30）─────────────────────────────────
// MagicaCloth.SetParameterChange()  (dump:529345 RVA 0xB9B4BC0)
// 内部 = IsValid() ? (process->cloth = this; ClothProcess.DataUpdate(process)) : return
// 只重算参数/TeamData，不重建 proxy mesh —— 改 blendWeight/animationPoseRatio 后必须调一次。
inline constexpr uintptr_t kClothSetParameterChange = 0xB9B4BC0;
inline constexpr uint8_t   kSetParamChangeHead[12] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20,
                                                      0x33, 0xD2, 0x48, 0x8B, 0xD9, 0xE8};

// MagicaCloth 组件上的"动画属性"缓存（dump:529256-529269）
//   animationPoseRatioProperty @0x4C   _animationPoseRatioProperty @0x50
//   blendWeightProperty        @0x7C   _blendWeightProperty        @0x80
// MagicaCloth.InitAnimationProperty（RVA 0xB9B4180）是 serializeData → 属性 的单向拷贝，
// 运行时 Animator 还能经 OnDidApplyAnimationProperties 反向驱动。所以改参数要三处都写：
//   serializeData(0x50 / 0x94) + property(0x4C / 0x7C) + cached(0x50 / 0x80)
// 注意 0x50 在 ClothSerializeData 上是 animationPoseRatio，在 MagicaCloth 上是它的缓存值，
// 两个不同对象同一偏移，别混。
inline constexpr uintptr_t kClothAnimPoseProp    = 0x4C;
inline constexpr uintptr_t kClothAnimPosePropCur = 0x50;
inline constexpr uintptr_t kClothBlendProp       = 0x7C;
inline constexpr uintptr_t kClothBlendPropCur    = 0x80;

// ── MagicaCloth2 参数全表（ClothSerializeData，dump:527245-527283）───────────
// 语义出处：ClothSerializeData.GetClothParameters（RVA 0xB9A0EF0）逐字段拷进
// ClothParameters，再由各 *Params.Convert(sdata, clothType) 落到求解器。
// 全部是"运行时可改"：改完调一次 MagicaCloth.SetParameterChange() 即可，无需重建
// proxy mesh。链路（IDA 已验）：
//   SetParameterChange（0xB9B4BC0）→ ClothProcess.DataUpdate（0xB99AED0）
//     → ClothSerializeData.DataValidate（0xB9A0AE0，钳制范围）
//     → TeamManager.parameterDirtyList.Add(process)
//   下一帧 TeamManager.AlwaysTeamUpdate（0xB9EDD20）遍历该名单：
//     call sub_18B99FA90 → GetClothParameters() 重算 process+0x78 的
//     ClothParameters（808 字节）→ 上传 TeamManager.parameterArray(+0x40)，
//     求解器每步现读。
//
// 例外（改了无效 / 改不了）：
//   connectionMode / rootBones / sourceRenderers   拓扑，建 proxy mesh 时定死
//   reductionSetting / customSkinningSetting / paintMaps   构建期
//   colliderCollisionConstraint.colliderList      ColliderManager.Register 只读一次
//   selfCollisionConstraint.selfMode=2            需要 proxy mesh 的自碰撞数据
//   springConstraint.*                            仅 BoneSpring 生效，BoneCloth 被强制 0
inline constexpr uintptr_t kSdConnectionMode  = 0x40;  // BoneConnectionMode
inline constexpr uintptr_t kSdGravity         = 0x7C;  // DataValidate 钳 0~20
inline constexpr uintptr_t kSdGravityDir      = 0x80;  // float3，DataValidate 归一化
inline constexpr uintptr_t kSdGravityFalloff  = 0x8C;
inline constexpr uintptr_t kSdStabilize       = 0x90;
inline constexpr uintptr_t kSdDamping         = 0x98;  // CurveSerializeData*
inline constexpr uintptr_t kSdRadius          = 0xA0;  // CurveSerializeData*（粒子半径）
inline constexpr uintptr_t kSdInertia         = 0xA8;
inline constexpr uintptr_t kSdTether          = 0xB0;
inline constexpr uintptr_t kSdDistance        = 0xB8;
inline constexpr uintptr_t kSdBending         = 0xC0;
inline constexpr uintptr_t kSdAngleRestore    = 0xC8;
inline constexpr uintptr_t kSdAngleLimit      = 0xD0;
inline constexpr uintptr_t kSdMotion          = 0xD8;
inline constexpr uintptr_t kSdWind            = 0xF0;  // WindSettings*（kSdSelfCollision 见上）
inline constexpr uintptr_t kSdSpring          = 0xF8;

// CurveSerializeData（dump:529102）
inline constexpr uintptr_t kCurveValue        = 0x10;  // Single
inline constexpr uintptr_t kCurveUse          = 0x14;  // Boolean（≠0 时 value 被曲线覆盖）
inline constexpr uintptr_t kCurveObj          = 0x18;  // AnimationCurve*

// 各约束的私有 SerializeData（都是引用类型，槽位里存指针）
//   distance（dump:528885）: { CurveSerializeData* stiffness @0x10 }
//   bending （dump:528901）: { Single stiffness @0x10 }        ← 裸 float，没有曲线
//   tether  （dump:528825）: { Single distanceCompression @0x10 }
//   inertia （dump:528005）: anchor@0x10 anchorInertia@0x18 worldInertia@0x1c
//                            movementInertiaSmoothing@0x20 movementSpeedLimit@0x28
//                            rotationSpeedLimit@0x30 localInertia@0x38
//                            depthInertia@0x50 centrifualAcceleration@0x54
//                            particleSpeedLimit@0x58 teleportMode@0x60
//   wind    （dump:529684）: influence@0x10 frequency@0x14 turbulence@0x18
//                            blend@0x1c synchronization@0x20 depthWeight@0x24
//                            movingWind@0x28
inline constexpr uintptr_t kDistanceStiffness = 0x10;
inline constexpr uintptr_t kBendingStiffness  = 0x10;
inline constexpr uintptr_t kTetherCompression = 0x10;

// RestorationSerializeData（dump:527627）
inline constexpr uintptr_t kRestUseAngle      = 0x10;
inline constexpr uintptr_t kRestStiffness     = 0x18;  // CurveSerializeData*
inline constexpr uintptr_t kRestVelAtten      = 0x20;
inline constexpr uintptr_t kRestGravityFalloff= 0x24;

// LimitSerializeData（dump:527653）
inline constexpr uintptr_t kLimitUseAngle     = 0x10;
inline constexpr uintptr_t kLimitAngleCurve   = 0x18;  // CurveSerializeData*
inline constexpr uintptr_t kLimitStiffness    = 0x20;

// motionConstraint SerializeData（dump:528177）—— 背挡 / 最大位移
inline constexpr uintptr_t kMotionUseMaxDist  = 0x10;
inline constexpr uintptr_t kMotionMaxDist     = 0x18;  // CurveSerializeData*
inline constexpr uintptr_t kMotionUseBackstop = 0x20;
inline constexpr uintptr_t kMotionBackstopRad = 0x24;  // 钳 0~10
inline constexpr uintptr_t kMotionBackstopDist= 0x28;  // CurveSerializeData*（钳 0~1）
inline constexpr uintptr_t kMotionStiffness   = 0x30;

// colliderCollisionConstraint 的私有 SerializeData（dump:527778）
inline constexpr uintptr_t kColliderLimitDist = 0x28;  // CurveSerializeData*（仅 BoneSpring 用）

// selfCollisionConstraint 的私有 SerializeData（dump:528262）
inline constexpr uintptr_t kSelfMode          = 0x10;  // SelfCollisionMode {None=0,FullMesh=2}
inline constexpr uintptr_t kSelfThickness     = 0x18;  // CurveSerializeData*
inline constexpr uintptr_t kSelfSyncMode      = 0x20;
inline constexpr uintptr_t kSelfClothMass     = 0x30;

// springConstraint 的私有 SerializeData（dump:528761）
inline constexpr uintptr_t kSpringUse         = 0x10;
inline constexpr uintptr_t kSpringPower       = 0x14;
inline constexpr uintptr_t kSpringLimit       = 0x18;
inline constexpr uintptr_t kSpringNormalRatio = 0x1C;
inline constexpr uintptr_t kSpringNoise       = 0x20;

// BoneConnectionMode（dump:530801）：Line 只有父→子的线，相邻裙片之间没有约束边；
// AutomaticMesh 才会把相邻线连成三角。这一项决定"被撞的骨能不能带邻居"，
// 且是构建期的，运行期改不了。
inline constexpr int32_t kBoneConnLine              = 0;
inline constexpr int32_t kBoneConnAutomaticMesh     = 1;
inline constexpr int32_t kBoneConnSequentialLoop    = 2;
inline constexpr int32_t kBoneConnSequentialNonLoop = 3;

// ── 序言烟测表 ──────────────────────────────────────────────────────────────
struct ProbeEntry {
    const char* name;
    uintptr_t   rva;
    uint8_t     head[12];
};

inline constexpr ProbeEntry kProbes[] = {
    {"RunAfterLateUpdate",          kRunAfterLateUpdate,      {0x48,0x83,0xEC,0x28,0x80,0x3D,0x5E,0x04,0xD1,0x0A,0x00,0x75}},
    {"UPlayerLoop.Dispatch",        kPlayerLoopDispatch,      {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x81,0xEC,0x90,0x00,0x00}},
    {"Transform.get_position",      kTransformGetPosition,    {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x33,0xC0}},
    {"Transform.set_position",      kTransformSetPosition,    {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.get_localPosition", kTransformGetLocalPosition,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x33,0xC0}},
    {"Transform.set_localPosition", kTransformSetLocalPosition,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.get_localRotation", kTransformGetLocalRotation,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.set_localRotation", kTransformSetLocalRotation,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.get_parent",        kTransformGetParent,      {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0x03,0x15,0x53}},
    {"Transform.get_childCount",    kTransformGetChildCount,  {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0x13,0xDD,0x52}},
    {"Transform.GetChild",          kTransformGetChild,       {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.get_localToWorld",  kTransformGetLocalToWorld,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.get_worldToLocal",  kTransformGetWorldToLocal,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.set_position",      kTransformSetPosition,    {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Transform.set_rotation",      kTransformSetRotation,    {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Behaviour.set_enabled",       kBehaviourSetEnabled,     {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Behaviour.get_enabled",       kBehaviourGetEnabled,     {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0xDB,0xF2,0x55}},
    {"Camera.get_main",             kCameraGetMain,           {0x48,0x83,0xEC,0x28,0x48,0x8B,0x05,0xAD,0x24,0x5C,0x04,0x48}},
    {"SMR.get_bones",               kSmrGetBones,             {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0x13,0xB0,0x57}},
    {"SMR.get_rootBone",            kSmrGetRootBone,          {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0x43,0xAF,0x57}},
    {"SMR.get_sharedMesh",          kSmrGetSharedMesh,        {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0x23,0xAF,0x57}},
    {"SMR.SetBlendShapeWeight",     kSmrSetBlendShapeWeight,  {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x30,0x48,0x8B}},
    {"SMR.GetBlendShapeWeight",     kSmrGetBlendShapeWeight,  {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Mesh.get_blendShapeCount",    kMeshGetBlendShapeCount,  {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0xDB,0x7A,0x58}},
    {"Mesh.GetBlendShapeName",      kMeshGetBlendShapeName,   {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B}},
    {"Mesh.get_bindposes",          kMeshGetBindposes,        {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0xB3,0x7B,0x58}},
    {"Camera.set_fieldOfView",      kCameraSetFieldOfView,    {0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0x05,0x6B,0x0E,0x5C}},
    {"Go.GetComponentsInChildren",  kGoGetComponentsInChildren,{0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89}},
    {"Component.get_gameObject",    kComponentGetGameObject,  {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0xDB,0xE1,0x55}},
    {"Object.get_name",             kObjectGetName,           {0x40,0x53,0x48,0x83,0xEC,0x20,0x80,0x3D,0xA2,0x44,0x55,0x04}},
    {"Animator.get_speed",          kAnimatorGetSpeed,        {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x05,0xEB,0xDF,0x5D}},
    {"Animator.set_speed",          kAnimatorSetSpeed,        {0x40,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0x05,0x93,0xD5,0x5D}},
    // 水印 UID：RefreshUidText 是下钩点，另两条是 detour 里直调的（同上，先验再调）
    {"RefreshUidText",              kRefreshUidText,           {0x48,0x89,0x54,0x24,0x10,0x53,0x48,0x83,0xEC,0x30,0x80,0x3D}},
    {"TMP_Text.set_text",           kTmpSetText,               {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x80,0xB9}},
    {"Object.op_Equality",          kObjectOpEquality,         {0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x80,0x3D}},
    // 布料探针：序言待运行时首验（探针自己会先比对再调用），先给通用形状做烟测。
    // 这些是 getter/thunk 型小函数，前 5 字节普遍是 48 89 5C 24 08 / 40 53 / sub rsp
    {"MagicaCloth.IsValid",         kMagicaClothIsValid,        {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0x33,0xC9,0xE8}},
    {"MagicaCloth.GetUsedTransform",kMagicaClothGetUsedTransform,{0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20,0x80,0x3D}},
    {"MagicaCloth.get_Process",     kMagicaClothGetProcess,     {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0x48,0x8B,0x49}},
    {"ClothProcess.IsState",        kClothProcessIsState,       {0x48,0x83,0xC1,0x20,0x45,0x33,0xC0,0xE9,0xD4,0x2D,0xFE,0x00}},
    {"MagicaTime.FrameUpdate",      kMagicaTimeManagerFrameUpdate,{0x40,0x53,0x48,0x83,0xEC,0x60,0x8B,0x41,0x10,0x48,0x8B,0xD9}},
    {"MagicaManager.GetUpdateLocation", kMagicaGetUpdateLocation, {0x48,0x83,0xEC,0x28,0x80,0x3D,0x8B,0xFC,0xB5,0x05,0x00,0x75}},
    {"MagicaManager.IsPlaying",     kMagicaIsPlaying,            {0x40,0x53,0x48,0x83,0xEC,0x20,0x80,0x3D,0xF1,0xEE,0xB5,0x05}},
    {"MagicaCloth.GetSerializeData2", kClothGetSerializeData2,   {0x48,0x8B,0x41,0x38,0xC3,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}},
    // 待机动画：DoPersonalAnim 是 Personal(46) 的唯一入口（OnUpdateDeltaTime 直接 call）
    {"IdleBehavior.DoPersonalAnim", kIdleBehaviorDoPersonalAnim, {0x40,0x56,0x48,0x81,0xEC,0xD0,0x00,0x00,0x00,0x80,0x3D,0x43}},
};

// 布料探针条目在 kProbes 里的索引（cloth_probe.cpp 用来取序言做 VerifyOne）
inline constexpr size_t kMagicaProbeCount = 8;
// 水印 UID 三条在 kProbes 里的位置（hide_uid.cpp 取序言做 VerifyOne）。
inline constexpr size_t kUidProbeCount    = 3;
// 待机动画 1 条追加在 kProbes 末尾，所以下面两组「按末尾算」的索引都要减掉它。
inline constexpr size_t kIdleProbeCount   = 1;
inline constexpr size_t kUidProbeRefreshIdx    = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount - kUidProbeCount + 0;
inline constexpr size_t kUidProbeSetTextIdx    = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount - kUidProbeCount + 1;
inline constexpr size_t kUidProbeOpEqualityIdx = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount - kUidProbeCount + 2;

// 两组索引都从 kProbeCount 往前数：先扣掉末尾的待机探针块，再扣布料块 / UID 块。
// 插错位置会被下面的 static_assert 挡在编译期。
static_assert(kProbes[kUidProbeRefreshIdx].rva    == kRefreshUidText,
              "kUidProbeRefreshIdx 与 kProbes 不同步");
static_assert(kProbes[kUidProbeSetTextIdx].rva    == kTmpSetText,
              "kUidProbeSetTextIdx 与 kProbes 不同步");
static_assert(kProbes[kUidProbeOpEqualityIdx].rva == kObjectOpEquality,
              "kUidProbeOpEqualityIdx 与 kProbes 不同步");
inline constexpr size_t kMagicaProbeIsValidIdx      = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 0;
inline constexpr size_t kMagicaProbeUsedTransformIdx = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 1;
inline constexpr size_t kMagicaProbeGetProcessIdx   = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 2;
inline constexpr size_t kMagicaProbeIsStateIdx      = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 3;
inline constexpr size_t kMagicaProbeFrameUpdateIdx  = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 4;
inline constexpr size_t kMagicaProbeGetUpdateLocIdx = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 5;
inline constexpr size_t kMagicaProbeIsPlayingIdx    = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 6;
inline constexpr size_t kMagicaProbeGetData2Idx     = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount - kMagicaProbeCount + 7;

inline constexpr size_t kIdleProbeDoPersonalAnimIdx = sizeof(kProbes)/sizeof(kProbes[0]) - kIdleProbeCount + 0;
static_assert(kProbes[kIdleProbeDoPersonalAnimIdx].rva == kIdleBehaviorDoPersonalAnim,
              "kIdleProbeDoPersonalAnimIdx 与 kProbes 不同步");

inline constexpr size_t kProbeCount = sizeof(kProbes) / sizeof(kProbes[0]);

} // namespace rva
