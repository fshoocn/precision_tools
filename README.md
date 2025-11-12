# Precision Tools - 高精度定时器与调度执行器

本项目提供了一个基于 C++ 的高性能动态链接库（DLL），以及一个相应的 Python 封装，旨在提供高精度的睡眠功能和类似于 Java `ScheduledThreadPoolExecutor` 的任务调度能力。

## 主要特性

- **高精度睡眠**: 提供 `PrecisionSleep` 模块，能够实现毫秒级的精确延时，远优于标准库中的 `time.sleep()`。
- **任务调度**: 提供 `ScheduledExecutor` 模块，它使用一个线程池来管理和执行任务。
- **一次性任务**: 可以调度一个任务，在指定的延迟后执行一次。
- **周期性任务**: 可以调度一个任务，在指定的初始延迟后，以固定的频率重复执行。
- **任务取消**: 支持通过任务 ID 取消已调度的任务。
- **跨语言使用**: 核心功能被导出为标准的 C 函数，使得该 DLL 也可以被其他支持 C 语言接口的编程语言调用。
- **目标精度**: 本 DLL 的设计目标精度为 1ms，所有精度统计均以“误差是否在 1ms 以内/以外”为主要口径。

## 构建

要使用此项目，您需要首先编译 C++ 源代码以生成 `PrecisionSleep.dll`。该 DLL 应放置在以下位置之一：
- 与您的 Python 脚本位于同一目录。
- 在系统的 `PATH` 环境变量所包含的目录中。
- 在常见的 CMake 构建输出目录中（例如 `build/`, `cmake-build-release/` 等），Python 脚本会自动搜索这些位置。

注意:
- Windows 平台会在初始化时将系统定时器精度临时提升至 1ms（timeBeginPeriod(1)），在清理时恢复。该操作可能增加系统功耗。

## 性能测试（基于 1ms 统计口径）

以下结果来自多轮自动化测试，均按“误差是否在 1ms 以内/以外”统计。

### 1) 延时精度（PrecisionSleep.sleep）

代表性目标延时的统计（括号内为 1ms 以外占比）：
- 0.1ms: 100.00% 在 1ms 内（0.00% 以外），最大误差 +0.8965ms
- 0.5ms: 99.99% 在 1ms 内（0.01% 以外），最大误差 +1.4008ms
- 1.0ms: 99.99% 在 1ms 内（0.01% 以外），最大误差 +1.1554ms
- 2.0ms: 99.98% 在 1ms 内（0.02% 以外），最大误差 +1.7413ms
- 5.0ms: 99.99% 在 1ms 内（0.01% 以外），最大误差 +1.8909ms
- 10.0ms: 99.97% 在 1ms 内（0.03% 以外），最大误差 +2.9908ms
- 20.0ms: 99.98% 在 1ms 内（0.02% 以外），最大误差 +2.5657ms
- 50.0ms: 99.98% 在 1ms 内（0.02% 以外），最大误差 +1.8155ms
- 100.0ms: 100.00% 在 1ms 内（0.00% 以外），最大误差 +0.4612ms

要点：
- 对于 1ms 及以上的睡眠目标，≥99.97% 的样本落在 1ms 以内。
- 极少数极端值可能超过 1ms，但通常小于 3ms。

### 2) 周期任务精度（schedule_at_fixed_rate）

代表性目标周期的统计（括号内为 1ms 以外占比）：
- 1.0ms: 100.00% 在 1ms 内（0.00% 以外），间隔标准差约 0.0137ms
- 2.0ms: 99.96% 在 1ms 内（0.04% 以外）
- 5.0ms: 100.00% 在 1ms 内（0.00% 以外）
- 10.0ms: 100.00% 在 1ms 内（0.00% 以外）
- 20.0ms: 99.90% 在 1ms 内（0.10% 以外）
- 50.0ms: 100.00% 在 1ms 内（0.00% 以外）
- 100.0ms: 99.90% 在 1ms 内（0.10% 以外）

要点：
- 高频（1–10ms）周期下，绝大多数间隔误差稳定在 1ms 以内。
- 周期性任务对系统负载更敏感，建议为 1ms 周期任务预留独立线程或绑定 CPU 亲和性以获得更稳定结果（可选优化，非必须）。

### 3) 吞吐量与并发

- 单次批量 1000 任务：
  - 线程池 1/2/4/8 线程，总耗时约 24.43/23.87/22.59/22.83ms
  - 吞吐量约 40,941 / 41,901 / 44,258 / 43,800 任务/秒
- 压力测试（1000 任务）：总耗时 19.97ms，吞吐量约 50,067 任务/秒

### 4) 任务取消与混合负载

- 取消测试：1000/1000 任务取消成功（100.00%）
- 混合负载（3s）：一次性任务 100 次；快速周期 ~301 次（预期 ~300 次）；慢速周期 ~61 次（预期 ~60 次）

## Python 用法（precision_tools.py）

`precision_tools.py` 模块是与此库交互的主要方式。

### 安装与设置

只需将 `precision_tools.py` 文件和编译好的 `PrecisionSleep.dll` 放在您的项目中即可。该模块没有外部 Python 依赖。

### `PrecisionSleep` 类

封装了高精度睡眠功能。建议使用 `with` 语句来管理其生命周期，以确保资源被正确初始化和清理。

#### 方法

- `sleep(milliseconds: float) -> bool`: 以高精度睡眠指定的毫秒数。支持浮点数。

#### 示例

```python
import time
from precision_tools import PrecisionSleep

try:
    with PrecisionSleep():
        print("睡眠 50.5ms...")
        start = time.perf_counter()
        PrecisionSleep.sleep(50.5)
        end = time.perf_counter()
        print(f"实际睡眠时间: {(end - start) * 1000:.2f}ms")
except (FileNotFoundError, RuntimeError) as e:
    print(f"PrecisionSleep 测试期间出错: {e}")
```

### `ScheduledExecutor` 类

一个强大的任务调度器，使用后台线程池执行延迟或周期性任务。建议使用 `with` 语句管理其生命周期。

#### 构造函数

- `__init__(self, thread_pool_size: int = 4)`: 创建一个执行器实例。
  - `thread_pool_size`: 线程池中的工作线程数量。

#### 主要方法

- `schedule(self, task: Callable, delay_ms: float, user_data=None) -> int`: 调度一个一次性任务。
  - `task`: 要执行的函数。该函数应接受两个参数：`task_id` (整数) 和 `user_data`。
  - `delay_ms`: 执行前的延迟时间（毫秒）。
  - `user_data`: 传递给任务函数的自定义数据。
  - 返回值：任务的唯一 ID。

- `schedule_at_fixed_rate(self, task: Callable, initial_delay_ms: float, period_ms: float, user_data=None) -> int`: 调度一个周期性任务。
  - `task`: 要周期性执行的函数。
  - `initial_delay_ms`: 首次执行前的延迟时间（毫秒）。
  - `period_ms`: 两次执行开始之间的间隔时间（毫秒）。
  - `user_data`: 传递给任务函数的自定义数据。
  - 返回值：任务的唯一 ID。

- `cancel_task(self, task_id: int) -> bool`: 取消一个已调度的任务。
  - `task_id`: 要取消的任务的 ID。
  - 返回值：如果任务成功取消，则为 `True`。

- `shutdown(self)`: 平滑地关闭执行器。它会等待正在执行的任务完成，但不再接受新任务。

#### 示例

```python
import time
import threading
from precision_tools import ScheduledExecutor

try:
    with ScheduledExecutor(thread_pool_size=2) as executor:
        print(f"执行器已创建，包含 {executor.get_thread_pool_size()} 个线程。")

        # 1. 调度一个一次性任务
        event1 = threading.Event()
        def delayed_task(task_id, user_data):
            print(f"延迟任务 {task_id} 已执行，用户数据: {user_data}")
            event1.set()

        print("调度一个一次性任务，在 100ms 后运行。")
        executor.schedule(delayed_task, 100, user_data={"message": "Hello!"})

        # 2. 调度一个周期性任务
        counter = {"value": 0}
        def periodic_task(task_id, user_data):
            counter["value"] += 1
            print(f"周期性任务 #{counter['value']} (ID: {task_id})")

        print("调度一个周期性任务，每 50ms 运行一次。")
        periodic_task_id = executor.schedule_at_fixed_rate(periodic_task, 0, 50)

        # 等待并验证
        event1.wait(0.5) # 等待一次性任务
        time.sleep(0.22) # 让周期性任务运行几次

        # 3. 取消周期性任务
        print(f"正在取消周期性任务 (ID: {periodic_task_id})...")
        if executor.cancel_task(periodic_task_id):
            print("周期性任务成功取消。")
        
        time.sleep(0.2)
        print("执行器即将关闭。")

    print("执行器已关闭。")

except (FileNotFoundError, RuntimeError) as e:
    print(f"ScheduledExecutor 测试期间出错: {e}")
```

## C++ DLL 导出接口

对于非 Python 用户，可以直接调用 DLL 导出的 C 函数。

### `PrecisionSleep` API

- `bool PrecisionSleep_initialize()`: 初始化高精度定时器系统。必须在使用 `sleep` 前调用。
- `void PrecisionSleep_cleanup()`: 清理资源。
- `bool PrecisionSleep_sleep(double milliseconds)`: 睡眠指定的毫秒数。

### `ScheduledExecutor` API

- `typedef void (*TaskCallbackFunc)(unsigned long long taskId, void* userData)`: 定义了任务回调函数的原型。

- `void* ScheduledExecutor_create(int threadPoolSize)`: 创建执行器实例。
- `bool ScheduledExecutor_initialize(void* executor)`: 初始化执行器。
- `void ScheduledExecutor_shutdown(void* executor)`: 关闭执行器。
- `void ScheduledExecutor_destroy(void* executor)`: 销毁执行器实例并释放内存。
- `bool ScheduledExecutor_isShutdown(void* executor)`: 检查执行器是否已关闭。
- `unsigned long long ScheduledExecutor_schedule(...)`: 调度一次性任务。
- `unsigned long long ScheduledExecutor_scheduleAtFixedRate(...)`: 调度周期性任务。
- `bool ScheduledExecutor_cancelTask(void* executor, unsigned long long taskId)`: 取消任务。
- `int ScheduledExecutor_getThreadPoolSize(void* executor)`: 获取线程池大小。
- `unsigned long long ScheduledExecutor_getPendingTaskCount(void* executor)`: 获取待处理任务数。

## 已知限制与建议
- 目标精度为 1ms：统计口径以“1ms 以内/以外”为准。对极短睡眠（<1ms），相对百分比误差可能较大，但绝对误差仍以 1ms 为主。
- Windows 环境下，系统定时器精度依赖全局设置；并发负载、CPU 睿频、节能策略都会影响尾部延迟。对关键路径任务建议关闭深度节能并固定性能状态。
