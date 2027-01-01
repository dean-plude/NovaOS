/*
 * uianimation.h — the Windows Animation Manager (uianimation.dll), version 1:
 * the manager, its variables and storyboards, transitions, the transition
 * library and factory, and the timer.  C and C++, the objbase.h way.
 */
#ifndef _UIANIMATION_H
#define _UIANIMATION_H

#include <objbase.h>

#ifndef _NOVA_DOUBLE_DEFINED
#define _NOVA_DOUBLE_DEFINED
typedef double DOUBLE;
#endif
typedef DOUBLE UI_ANIMATION_SECONDS;
#define UI_ANIMATION_SECONDS_EVENTUALLY (-1)
#define UI_ANIMATION_REPEAT_INDEFINITELY (-1)
typedef struct __UI_ANIMATION_KEYFRAME { int unused; } *UI_ANIMATION_KEYFRAME;
#define UI_ANIMATION_KEYFRAME_STORYBOARD_START ((UI_ANIMATION_KEYFRAME)(LONG_PTR)-1)

typedef enum { UI_ANIMATION_UPDATE_NO_CHANGE = 0, UI_ANIMATION_UPDATE_VARIABLES_CHANGED = 1 } UI_ANIMATION_UPDATE_RESULT;
typedef enum { UI_ANIMATION_MANAGER_IDLE = 0, UI_ANIMATION_MANAGER_BUSY = 1 } UI_ANIMATION_MANAGER_STATUS;
typedef enum { UI_ANIMATION_MODE_DISABLED = 0, UI_ANIMATION_MODE_SYSTEM_DEFAULT = 1,
               UI_ANIMATION_MODE_ENABLED = 2 } UI_ANIMATION_MODE;
typedef enum { UI_ANIMATION_ROUNDING_NEAREST = 0, UI_ANIMATION_ROUNDING_FLOOR = 1,
               UI_ANIMATION_ROUNDING_CEILING = 2 } UI_ANIMATION_ROUNDING_MODE;
typedef enum { UI_ANIMATION_SCHEDULING_UNEXPECTED_FAILURE = 0, UI_ANIMATION_SCHEDULING_INSUFFICIENT_PRIORITY = 1,
               UI_ANIMATION_SCHEDULING_ALREADY_SCHEDULED = 2, UI_ANIMATION_SCHEDULING_SUCCEEDED = 3,
               UI_ANIMATION_SCHEDULING_DEFERRED = 4 } UI_ANIMATION_SCHEDULING_RESULT;
typedef enum { UI_ANIMATION_STORYBOARD_BUILDING = 0, UI_ANIMATION_STORYBOARD_SCHEDULED = 1,
               UI_ANIMATION_STORYBOARD_CANCELLED = 2, UI_ANIMATION_STORYBOARD_PLAYING = 3,
               UI_ANIMATION_STORYBOARD_TRUNCATED = 4, UI_ANIMATION_STORYBOARD_FINISHED = 5,
               UI_ANIMATION_STORYBOARD_READY = 6,
               UI_ANIMATION_STORYBOARD_INSUFFICIENT_PRIORITY = 7 } UI_ANIMATION_STORYBOARD_STATUS;
typedef enum { UI_ANIMATION_SLOPE_INCREASING = 0, UI_ANIMATION_SLOPE_DECREASING = 1 } UI_ANIMATION_SLOPE;
typedef enum { UI_ANIMATION_IDLE_BEHAVIOR_CONTINUE = 0, UI_ANIMATION_IDLE_BEHAVIOR_DISABLE = 1 } UI_ANIMATION_IDLE_BEHAVIOR;
typedef enum { UI_ANIMATION_TIMER_CLIENT_IDLE = 0, UI_ANIMATION_TIMER_CLIENT_BUSY = 1 } UI_ANIMATION_TIMER_CLIENT_STATUS;
typedef enum { UI_ANIMATION_DEPENDENCY_NONE = 0, UI_ANIMATION_DEPENDENCY_INTERMEDIATE_VALUES = 0x1,
               UI_ANIMATION_DEPENDENCY_FINAL_VALUE = 0x2, UI_ANIMATION_DEPENDENCY_FINAL_VELOCITY = 0x4,
               UI_ANIMATION_DEPENDENCY_DURATION = 0x8 } UI_ANIMATION_DEPENDENCIES;
typedef enum { UI_ANIMATION_PRIORITY_EFFECT_FAILURE = 0, UI_ANIMATION_PRIORITY_EFFECT_DELAY = 1 } UI_ANIMATION_PRIORITY_EFFECT;

#define UI_E_CREATE_WRAPPER_FAILED         ((HRESULT)0x80020001)
#define UI_E_STORYBOARD_ACTIVE             ((HRESULT)0x802A0001)
#define UI_E_STORYBOARD_NOT_PLAYING        ((HRESULT)0x802A0002)
#define UI_E_START_KEYFRAME_AFTER_END      ((HRESULT)0x802A0003)
#define UI_E_END_KEYFRAME_NOT_DETERMINED   ((HRESULT)0x802A0004)
#define UI_E_LOOPS_OVERLAP                 ((HRESULT)0x802A0005)
#define UI_E_TRANSITION_ALREADY_USED       ((HRESULT)0x802A0006)
#define UI_E_TRANSITION_NOT_IN_STORYBOARD  ((HRESULT)0x802A0007)
#define UI_E_TRANSITION_ECLIPSED           ((HRESULT)0x802A0008)
#define UI_E_TIME_BEFORE_LAST_UPDATE       ((HRESULT)0x802A0009)
#define UI_E_TIMER_CLIENT_ALREADY_CONNECTED ((HRESULT)0x802A000A)
#define UI_E_INVALID_DIMENSION             ((HRESULT)0x802A000B)
#define UI_E_PRIMITIVE_OUT_OF_BOUNDS       ((HRESULT)0x802A000C)

DEFINE_GUID(CLSID_UIAnimationManager,            0x4C1FC63A, 0x695C, 0x47E8, 0xA3, 0x39, 0x1A, 0x19, 0x4B, 0xE3, 0xD0, 0xB8);
DEFINE_GUID(CLSID_UIAnimationTransitionLibrary,  0x1D6322AD, 0xAA85, 0x4EF5, 0xA8, 0x28, 0x86, 0xD7, 0x10, 0x67, 0xD1, 0x45);
DEFINE_GUID(CLSID_UIAnimationTransitionFactory,  0x8A9B1CDD, 0xFCD7, 0x419C, 0x8B, 0x44, 0x42, 0xFD, 0x17, 0xDB, 0x18, 0x87);
DEFINE_GUID(CLSID_UIAnimationTimer,              0xBFCD4A0C, 0x06B6, 0x4384, 0xB7, 0x68, 0x0D, 0xAA, 0x79, 0x2C, 0x38, 0x0E);
DEFINE_GUID(IID_IUIAnimationManager,             0x9169896C, 0xAC8D, 0x4E7D, 0x94, 0xE5, 0x67, 0xFA, 0x4D, 0xC2, 0xF2, 0xE8);
DEFINE_GUID(IID_IUIAnimationVariable,            0x8CEEB155, 0x2849, 0x4CE5, 0x94, 0x48, 0x91, 0xFF, 0x70, 0xE1, 0xE4, 0xD9);
DEFINE_GUID(IID_IUIAnimationStoryboard,          0xA8FF128F, 0x9BF9, 0x4AF1, 0x9E, 0x67, 0xE5, 0xE4, 0x10, 0xDE, 0xFB, 0x84);
DEFINE_GUID(IID_IUIAnimationTransition,          0xDC6CE252, 0xF731, 0x41CF, 0xB6, 0x10, 0x61, 0x4B, 0x6C, 0xA0, 0x49, 0xAD);
DEFINE_GUID(IID_IUIAnimationManagerEventHandler, 0x783321ED, 0x78A3, 0x4366, 0xB5, 0x74, 0x6A, 0xF6, 0x07, 0xA6, 0x47, 0x88);
DEFINE_GUID(IID_IUIAnimationVariableChangeHandler, 0x6358B7BA, 0x87D2, 0x42D5, 0xBF, 0x71, 0x82, 0xE9, 0x19, 0xDD, 0x58, 0x62);
DEFINE_GUID(IID_IUIAnimationVariableIntegerChangeHandler, 0xBB3E1550, 0x356E, 0x44B0, 0x99, 0xDA, 0x85, 0xAC, 0x60, 0x17, 0x86, 0x5E);
DEFINE_GUID(IID_IUIAnimationInterpolator,        0x7815CBBA, 0xDDF7, 0x478C, 0xA4, 0x6C, 0x7B, 0x6C, 0x73, 0x8B, 0x79, 0x78);
DEFINE_GUID(IID_IUIAnimationTransitionFactory,   0xFCD91E03, 0x3E3B, 0x45AD, 0xBB, 0xB1, 0x6D, 0xFC, 0x81, 0x53, 0x74, 0x3D);
DEFINE_GUID(IID_IUIAnimationTransitionLibrary,   0xCA5A14B1, 0xD24F, 0x48B8, 0x8F, 0xE4, 0xC7, 0x81, 0x69, 0xBA, 0x95, 0x4E);
DEFINE_GUID(IID_IUIAnimationTimer,               0x6B0EFAD1, 0xA053, 0x41D6, 0x90, 0x85, 0x33, 0xA6, 0x89, 0x14, 0x46, 0x65);
DEFINE_GUID(IID_IUIAnimationTimerUpdateHandler,  0x195509B7, 0x5D5E, 0x4E3E, 0xB2, 0x78, 0xEE, 0x37, 0x59, 0xB3, 0x67, 0xAD);

typedef interface IUIAnimationStoryboard IUIAnimationStoryboard;
typedef interface IUIAnimationVariable IUIAnimationVariable;
typedef interface IUIAnimationTransition IUIAnimationTransition;

#undef INTERFACE
#define INTERFACE IUIAnimationManagerEventHandler
DECLARE_INTERFACE_(IUIAnimationManagerEventHandler, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(OnManagerStatusChanged)(THIS_ UI_ANIMATION_MANAGER_STATUS newStatus,
                                      UI_ANIMATION_MANAGER_STATUS previousStatus) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationVariableChangeHandler
DECLARE_INTERFACE_(IUIAnimationVariableChangeHandler, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(OnValueChanged)(THIS_ IUIAnimationStoryboard *storyboard, IUIAnimationVariable *variable,
                              DOUBLE newValue, DOUBLE previousValue) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationVariableIntegerChangeHandler
DECLARE_INTERFACE_(IUIAnimationVariableIntegerChangeHandler, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(OnIntegerValueChanged)(THIS_ IUIAnimationStoryboard *storyboard, IUIAnimationVariable *variable,
                                     INT32 newValue, INT32 previousValue) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationVariable
DECLARE_INTERFACE_(IUIAnimationVariable, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(GetValue)(THIS_ DOUBLE *value) PURE;
    STDMETHOD(GetFinalValue)(THIS_ DOUBLE *finalValue) PURE;
    STDMETHOD(GetPreviousValue)(THIS_ DOUBLE *previousValue) PURE;
    STDMETHOD(GetIntegerValue)(THIS_ INT32 *value) PURE;
    STDMETHOD(GetFinalIntegerValue)(THIS_ INT32 *finalValue) PURE;
    STDMETHOD(GetPreviousIntegerValue)(THIS_ INT32 *previousValue) PURE;
    STDMETHOD(GetCurrentStoryboard)(THIS_ IUIAnimationStoryboard **storyboard) PURE;
    STDMETHOD(SetLowerBound)(THIS_ DOUBLE bound) PURE;
    STDMETHOD(SetUpperBound)(THIS_ DOUBLE bound) PURE;
    STDMETHOD(SetRoundingMode)(THIS_ UI_ANIMATION_ROUNDING_MODE mode) PURE;
    STDMETHOD(SetTag)(THIS_ IUnknown *object, UINT32 id) PURE;
    STDMETHOD(GetTag)(THIS_ IUnknown **object, UINT32 *id) PURE;
    STDMETHOD(SetVariableChangeHandler)(THIS_ IUIAnimationVariableChangeHandler *handler) PURE;
    STDMETHOD(SetVariableIntegerChangeHandler)(THIS_ IUIAnimationVariableIntegerChangeHandler *handler) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationTransition
DECLARE_INTERFACE_(IUIAnimationTransition, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(SetInitialValue)(THIS_ DOUBLE value) PURE;
    STDMETHOD(SetInitialVelocity)(THIS_ DOUBLE velocity) PURE;
    STDMETHOD(IsDurationKnown)(THIS) PURE;
    STDMETHOD(GetDuration)(THIS_ UI_ANIMATION_SECONDS *duration) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationStoryboard
DECLARE_INTERFACE_(IUIAnimationStoryboard, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(AddTransition)(THIS_ IUIAnimationVariable *variable, IUIAnimationTransition *transition) PURE;
    STDMETHOD(AddKeyframeAtOffset)(THIS_ UI_ANIMATION_KEYFRAME existingKeyframe, UI_ANIMATION_SECONDS offset,
                                   UI_ANIMATION_KEYFRAME *keyframe) PURE;
    STDMETHOD(AddKeyframeAfterTransition)(THIS_ IUIAnimationTransition *transition, UI_ANIMATION_KEYFRAME *keyframe) PURE;
    STDMETHOD(AddTransitionAtKeyframe)(THIS_ IUIAnimationVariable *variable, IUIAnimationTransition *transition,
                                       UI_ANIMATION_KEYFRAME startKeyframe) PURE;
    STDMETHOD(AddTransitionBetweenKeyframes)(THIS_ IUIAnimationVariable *variable, IUIAnimationTransition *transition,
                                             UI_ANIMATION_KEYFRAME startKeyframe, UI_ANIMATION_KEYFRAME endKeyframe) PURE;
    STDMETHOD(RepeatBetweenKeyframes)(THIS_ UI_ANIMATION_KEYFRAME startKeyframe, UI_ANIMATION_KEYFRAME endKeyframe,
                                      INT32 repetitionCount) PURE;
    STDMETHOD(HoldVariable)(THIS_ IUIAnimationVariable *variable) PURE;
    STDMETHOD(SetLongestAcceptableDelay)(THIS_ UI_ANIMATION_SECONDS delay) PURE;
    STDMETHOD(Schedule)(THIS_ UI_ANIMATION_SECONDS timeNow, UI_ANIMATION_SCHEDULING_RESULT *schedulingResult) PURE;
    STDMETHOD(Conclude)(THIS) PURE;
    STDMETHOD(Finish)(THIS_ UI_ANIMATION_SECONDS completionDeadline) PURE;
    STDMETHOD(Abandon)(THIS) PURE;
    STDMETHOD(SetTag)(THIS_ IUnknown *object, UINT32 id) PURE;
    STDMETHOD(GetTag)(THIS_ IUnknown **object, UINT32 *id) PURE;
    STDMETHOD(GetStatus)(THIS_ UI_ANIMATION_STORYBOARD_STATUS *status) PURE;
    STDMETHOD(GetElapsedTime)(THIS_ UI_ANIMATION_SECONDS *elapsedTime) PURE;
    STDMETHOD(SetStoryboardEventHandler)(THIS_ IUnknown *handler) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationManager
DECLARE_INTERFACE_(IUIAnimationManager, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(CreateAnimationVariable)(THIS_ DOUBLE initialValue, IUIAnimationVariable **variable) PURE;
    STDMETHOD(ScheduleTransition)(THIS_ IUIAnimationVariable *variable, IUIAnimationTransition *transition,
                                  UI_ANIMATION_SECONDS timeNow) PURE;
    STDMETHOD(CreateStoryboard)(THIS_ IUIAnimationStoryboard **storyboard) PURE;
    STDMETHOD(FinishAllStoryboards)(THIS_ UI_ANIMATION_SECONDS completionDeadline) PURE;
    STDMETHOD(AbandonAllStoryboards)(THIS) PURE;
    STDMETHOD(Update)(THIS_ UI_ANIMATION_SECONDS timeNow, UI_ANIMATION_UPDATE_RESULT *updateResult) PURE;
    STDMETHOD(GetVariableFromTag)(THIS_ IUnknown *object, UINT32 id, IUIAnimationVariable **variable) PURE;
    STDMETHOD(GetStoryboardFromTag)(THIS_ IUnknown *object, UINT32 id, IUIAnimationStoryboard **storyboard) PURE;
    STDMETHOD(GetStatus)(THIS_ UI_ANIMATION_MANAGER_STATUS *status) PURE;
    STDMETHOD(SetAnimationMode)(THIS_ UI_ANIMATION_MODE mode) PURE;
    STDMETHOD(Pause)(THIS) PURE;
    STDMETHOD(Resume)(THIS) PURE;
    STDMETHOD(SetManagerEventHandler)(THIS_ IUIAnimationManagerEventHandler *handler) PURE;
    STDMETHOD(SetCancelPriorityComparison)(THIS_ IUnknown *comparison) PURE;
    STDMETHOD(SetTrimPriorityComparison)(THIS_ IUnknown *comparison) PURE;
    STDMETHOD(SetCompressPriorityComparison)(THIS_ IUnknown *comparison) PURE;
    STDMETHOD(SetConcludePriorityComparison)(THIS_ IUnknown *comparison) PURE;
    STDMETHOD(SetDefaultLongestAcceptableDelay)(THIS_ UI_ANIMATION_SECONDS delay) PURE;
    STDMETHOD(Shutdown)(THIS) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationInterpolator
DECLARE_INTERFACE_(IUIAnimationInterpolator, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(SetInitialValueAndVelocity)(THIS_ DOUBLE initialValue, DOUBLE initialVelocity) PURE;
    STDMETHOD(SetDuration)(THIS_ UI_ANIMATION_SECONDS duration) PURE;
    STDMETHOD(GetDuration)(THIS_ UI_ANIMATION_SECONDS *duration) PURE;
    STDMETHOD(GetFinalValue)(THIS_ DOUBLE *value) PURE;
    STDMETHOD(InterpolateValue)(THIS_ UI_ANIMATION_SECONDS offset, DOUBLE *value) PURE;
    STDMETHOD(InterpolateVelocity)(THIS_ UI_ANIMATION_SECONDS offset, DOUBLE *velocity) PURE;
    STDMETHOD(GetDependencies)(THIS_ UI_ANIMATION_DEPENDENCIES *initialValueDependencies,
                               UI_ANIMATION_DEPENDENCIES *initialVelocityDependencies,
                               UI_ANIMATION_DEPENDENCIES *durationDependencies) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationTransitionFactory
DECLARE_INTERFACE_(IUIAnimationTransitionFactory, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(CreateTransition)(THIS_ IUIAnimationInterpolator *interpolator, IUIAnimationTransition **transition) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationTransitionLibrary
DECLARE_INTERFACE_(IUIAnimationTransitionLibrary, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(CreateInstantaneousTransition)(THIS_ DOUBLE finalValue, IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateConstantTransition)(THIS_ UI_ANIMATION_SECONDS duration, IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateDiscreteTransition)(THIS_ UI_ANIMATION_SECONDS delay, DOUBLE finalValue, UI_ANIMATION_SECONDS hold,
                                        IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateLinearTransition)(THIS_ UI_ANIMATION_SECONDS duration, DOUBLE finalValue,
                                      IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateLinearTransitionFromSpeed)(THIS_ DOUBLE speed, DOUBLE finalValue,
                                               IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateSinusoidalTransitionFromVelocity)(THIS_ UI_ANIMATION_SECONDS duration, UI_ANIMATION_SECONDS period,
                                                      IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateSinusoidalTransitionFromRange)(THIS_ UI_ANIMATION_SECONDS duration, DOUBLE minimumValue,
                                                   DOUBLE maximumValue, UI_ANIMATION_SECONDS period,
                                                   UI_ANIMATION_SLOPE slope, IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateAccelerateDecelerateTransition)(THIS_ UI_ANIMATION_SECONDS duration, DOUBLE finalValue,
                                                    DOUBLE accelerationRatio, DOUBLE decelerationRatio,
                                                    IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateReversalTransition)(THIS_ UI_ANIMATION_SECONDS duration, IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateCubicTransition)(THIS_ UI_ANIMATION_SECONDS duration, DOUBLE finalValue, DOUBLE finalVelocity,
                                     IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateSmoothStopTransition)(THIS_ UI_ANIMATION_SECONDS maximumDuration, DOUBLE finalValue,
                                          IUIAnimationTransition **transition) PURE;
    STDMETHOD(CreateParabolicTransitionFromAcceleration)(THIS_ DOUBLE finalValue, DOUBLE finalVelocity,
                                                         DOUBLE acceleration, IUIAnimationTransition **transition) PURE;
    END_INTERFACE
};

#undef INTERFACE
#define INTERFACE IUIAnimationTimer
DECLARE_INTERFACE_(IUIAnimationTimer, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(SetTimerUpdateHandler)(THIS_ IUnknown *updateHandler, UI_ANIMATION_IDLE_BEHAVIOR idleBehavior) PURE;
    STDMETHOD(SetTimerEventHandler)(THIS_ IUnknown *handler) PURE;
    STDMETHOD(Enable)(THIS) PURE;
    STDMETHOD(Disable)(THIS) PURE;
    STDMETHOD(IsEnabled)(THIS) PURE;
    STDMETHOD(GetTime)(THIS_ UI_ANIMATION_SECONDS *seconds) PURE;
    STDMETHOD(SetFrameRateThreshold)(THIS_ UINT32 framesPerSecond) PURE;
    END_INTERFACE
};
#undef INTERFACE

#endif
