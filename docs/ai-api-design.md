# 墨卷 · AI 接入与 API 接口设计（仅设计稿，尚未实现）

> 状态：设计稿（2026-12-31）。本轮只确定接口边界与数据约定，**不写实现代码**；按用户要求排在靠后阶段（阅读窗口、设置页、内容源之后）。
>
> 目标：让墨卷既能作为“被 AI 调用的本地书库”，也能作为“调用 AI 的阅读器”。所有 AI 能力都遵守同一条底线：**本地优先、用户知情、写操作可撤销、隐私模式一键关闭**。

## 1. 设计原则

1. **AI 不直接碰 SQLite、不直接读写文件系统**：所有能力先收口到应用内的 `LibraryService` / `AiFacade`，外部接口与界面共用同一套 DAO 与校验规则（标签归一、收藏 0~5、标题非空等）。
2. **读写分离、写操作需授权**：读接口可单独授权；改简介 / 加标签 / 改评分 / 改大池等写接口必须带用户确认或显式 scope。
3. **默认关闭、仅本机回环**：API 服务默认不启动；开启后只监听 `127.0.0.1`，随机端口 + 临时访问令牌，不监听 `0.0.0.0`、不开放跨域。
4. **协议稳定、版本先行**：路径前缀 `/api/v1`；返回值统一信封；新增字段不删旧字段；破坏性变更另开 `/api/v2`。
5. **AI 只做建议，不替用户做决定**：自动标签订阅、简介润色、分类建议等都先产出“建议草稿”，用户确认后再写库。

## 2. 总体架构

```
┌──────────────────────────┐        ┌───────────────────────────┐
│ 外部 AI 客户端 / Agent    │        │  墨卷内置 AI 助手（以后）  │
│ (Claude / GPT / 本地模型) │        │  对话、总结、翻译、推荐     │
└────────────┬─────────────┘        └─────────────┬─────────────┘
             │ 本机 HTTP (JSON) / MCP              │ 进程内调用
             ▼                                     ▼
┌──────────────────────────────────────────────────────────────┐
│                     AiFacade（应用服务层）                     │
│  - 能力开关 / 隐私模式检查 / scope 鉴权 / 写操作确认 / 审计日志    │
│  - 参数校验、错误码、幂等、分页、敏感字段裁剪                      │
└───────────────┬──────────────────────────────┬───────────────┘
                │                              │
                ▼                              ▼
┌──────────────────────────────┐   ┌──────────────────────────────┐
│ 现有数据层（同一套 DAO）        │   │ LlmProvider（出站模型适配）    │
│ BookDao / FileDao / ChapterDao│   │ OpenAI 兼容 / 本地模型          │
│ ReadingDao / OrganizationDao  │   │ 凭据走系统凭据库，不进 QSettings │
│ AppSettings（仅暴露白名单）     │   └──────────────────────────────┘
└──────────────────────────────┘
```

### 2.1 两条边界要分清

- **入站接口（给 AI 用的 API）**：外部 AI / Agent 调用墨卷，读取书库、当前阅读上下文、统计，或在授权后提交修改。
- **出站接口（墨卷调用 AI）**：墨卷把整理好的上下文发给模型（OpenAI 兼容接口或本地模型），拿回摘要 / 翻译 / 标签建议等。

两者都通过 `AiFacade`，不各自绕开权限与数据校验。

## 3. 传输层与接入方式

### 3.1 本机 HTTP + JSON（主方案）

- 监听地址：`http://127.0.0.1:<随机端口>/api/v1`
- 启动方式：设置 → 隐私与高级 → 「AI 接入」开关；开启后显示端口与一次性配对码。
- 鉴权：`Authorization: Bearer <token>`；token 只在用户确认配对时展示一次，存系统凭据库（Windows Credential Manager），不写 QSettings、不写日志。可用 `POST /api/v1/auth/pair`（仅本机、带配对码）换取。
- 请求 / 响应均为 UTF-8 JSON；图片接口返回 `image/jpeg` 或 `image/png`，支持 `ETag` 与 `Range`。
- 不需要 SSE 之外的长连接；事件用 SSE `GET /api/v1/events`（可选）。

### 3.2 MCP 适配（第二阶段）

把下面的读能力注册成 MCP tools（`search_library`、`get_book`、`get_reading_context`、`get_reading_stats`、`list_chapters`、`get_tag_catalog`），写能力注册为需要用户确认的 tools。MCP 只是适配层，底层仍调用同一套 `/api/v1` 或 `AiFacade`。

### 3.3 返回信封约定

成功：

```json
{ "ok": true, "data": { }, "meta": { "request_id": "..." } }
```

失败：

```json
{
  "ok": false,
  "error": {
    "code": "BOOK_NOT_FOUND",
    "message": "条目不存在或已被移除"
  },
  "meta": { "request_id": "..." }
}
```

错误码至少包含：`UNAUTHORIZED`、`FORBIDDEN_SCOPE`、`PRIVACY_MODE`、`INVALID_ARGUMENT`、`BOOK_NOT_FOUND`、`PAGE_OUT_OF_RANGE`、`TAG_INVALID`、`CONFLICT`、`RATE_LIMITED`、`NOT_IMPLEMENTED`、`INTERNAL_ERROR`。

## 4. 权限范围（Scopes）

| scope | 说明 |
| --- | --- |
| `library.read` | 查书目、简介、章节、标签、文件元信息（不含真实绝对路径，除非另外授权） |
| `context.read` | 读取“当前正在读的书 / 页 / 章节 / 进度” |
| `progress.read` | 阅读进度、阅读历史、阅读统计（可聚合后返回） |
| `progress.write` | 写入阅读进度 / 待读清单（默认不开放给第三方，仅内置助手） |
| `library.write` | 改简介、标题、作者、评分、标签关联（需逐项确认或会话级授权） |
| `catalog.write` | 改标签大池 / 固定小池（高危，默认禁用，仅设置页内操作） |
| `events.subscribe` | 订阅书库变化事件 |
| `files.read` | 读取漫画页图片 / 封面图；小说章节正文（以后支持 TXT / EPUB 后） |

- 用户可在设置里逐个客户端查看、撤销授权。
- 开启「隐私模式」时，所有 AI 入站接口直接返回 `PRIVACY_MODE`（内置助手也不发送任何网络请求）。

## 5. 资源与接口清单

### 5.1 系统 / 授权

| 方法 | 路径 | scope | 说明 |
| --- | --- | --- | --- |
| `GET` | `/api/v1/health` | 无 | 是否开启、版本、能力列表（不泄露书库内容） |
| `POST` | `/api/v1/auth/pair` | 无 | 本机配对码换 token（仅 127.0.0.1） |
| `GET` | `/api/v1/capabilities` | 已鉴权 | 当前可用能力、是否支持写操作、限制上限 |

### 5.2 书库读取

| 方法 | 路径 | scope | 说明 |
| --- | --- | --- | --- |
| `GET` | `/api/v1/books` | `library.read` | 支持 `type=comic|novel`、`search`、`tag`、`favorite`、`sort`、`limit<=100`、`offset`、`fields` |
| `GET` | `/api/v1/books/{id}` | `library.read` | 条目详情（标题 / 作者 / 简介 / 类型 / 评分 / 标签 / 格式 / 页数或章节数 / 导入时间；路径默认脱敏为文件名） |
| `GET` | `/api/v1/books/{id}/chapters` | `library.read` | 漫画返回分卷 / 话，小说返回章节列表（标题、序号、字数） |
| `GET` | `/api/v1/books/{id}/pages` | `library.read` | 漫画页元信息：总数、每页序号与尺寸（不直接吐路径） |
| `GET` | `/api/v1/books/{id}/pages/{page}/image` | `files.read` | 返回单页图片字节；`page` 从 0 开始，支持 `?maxWidth=1600` 等比缩放；防目录穿越，只允许该书 `book_files` 内的真实条目 |
| `GET` | `/api/v1/books/{id}/progress` | `progress.read` | 当前进度 |
| `GET` | `/api/v1/books/{id}/tags` | `library.read` | 该书的标签列表 |
| `GET` | `/api/v1/reading/current` | `context.read` | 当前阅读上下文：正在读的书、页码 / 章节、进度、窗口状态（仅当用户开启“允许读取当前阅读”）；没有阅读时返回 `null` |
| `GET` | `/api/v1/reading/stats` | `progress.read` | 按天聚合时长 / 次数 / 最近在读（只返回聚合结果） |
| `GET` | `/api/v1/tags/catalog` | `library.read` | 指定 `type=comic|novel` 的内置大池 + 自定义分组 + 固定小池（与设置页同源） |

列表统一返回：

```json
{
  "ok": true,
  "data": {
    "items": [ { "id": 17, "type": "comic", "title": "xkcd_Geek_Collection_03", "author": "", "favoriteLevel": 0, "tags": ["科幻"] } ],
    "total": 17,
    "limit": 50,
    "offset": 0
  }
}
```

### 5.3 写操作（全部需要确认或 `library.write`）

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| `PATCH` | `/api/v1/books/{id}` | 仅允许改 `description / author / title / favoriteLevel` 中显式给出的字段；`title` 非空；返回修改后的资源 |
| `POST` | `/api/v1/books/{id}/tags` | body `{ "name": "科幻", "source": "catalog|custom" }`；重名幂等返回 200；走 `OrganizationDao::ensureTag` |
| `DELETE` | `/api/v1/books/{id}/tags/{name}` | 移除标签关联；不存在返回 204 |
| `POST` | `/api/v1/books/{id}/favorite` | body `{ "level": 0..5 }`；等价于 PATCH favoriteLevel，单独提供方便 AI 调用 |
| `POST` | `/api/v1/proposals` | **推荐写路径**：AI 提交修改建议（简介润色、标签建议、分类建议），返回 `proposalId`；由界面弹出卡片让用户确认后再落库 |

`POST /api/v1/proposals` 请求示例：

```json
{
  "target": { "type": "book", "id": 17 },
  "changes": {
    "description": "xkcd 极客漫画精选第三辑：……",
    "tagsAdd": ["科幻", "搞笑"],
    "favoriteLevel": 4
  },
  "reason": "根据全书 13 页内容整理",
  "client": "local-assistant"
}
```

响应返回 `proposalId` 与 `status: "pending"`；用户确认后状态变为 `accepted` 并在 `GET /api/v1/proposals/{id}` 可查。提案有效期 24 小时，不直接写库。

### 5.4 事件（可选）

`GET /api/v1/events`（SSE，scope `events.subscribe`）推送：

- `book.updated` / `book.tags_changed` / `book.progress_changed`
- `catalog.changed`（大池 / 小池变化）
- 事件只带 `bookId` 与变化类型，不带敏感路径或正文；客户端收到后自行重新拉取。

## 6. 阅读上下文对象（给 AI 的“当前画面”）

`GET /api/v1/reading/current` 返回结构示意：

```json
{
  "ok": true,
  "data": {
    "book": { "id": 17, "type": "comic", "title": "xkcd_Geek_Collection_03", "author": "", "description": "…" },
    "progress": { "pageIndex": 4, "pageCount": 13, "percent": 30.8, "chapterIndex": 0, "updatedAt": 1798690860 },
    "view": { "pageImageUrl": "/api/v1/books/17/pages/4/image", "width": 1200, "height": 900 },
    "tags": ["科幻", "搞笑"],
    "recentPages": [2, 3, 4]
  }
}
```

- 漫画只下发当前页与前后各 N 页（N 由设置里“AI 可读取上下文页数”决定，默认 1，范围 0~3），不把整本漫画图片批量交给外部。
- 小说只下发当前章节及前后各 1 章文本（以后实现 TXT / EPUB 后）；每段有长度上限。
- 严禁默认把整本书 / 所有历史发给模型；所有上下文都经 `ContextBuilder` 按 token 预算裁剪并脱敏绝对路径。

## 7. 出站模型接口（墨卷调用 AI）

界面不直接拼 HTTP 请求，统一经 `LlmProvider` 抽象：

```cpp
class LlmProvider : public QObject {
    Q_OBJECT
public:
    virtual void chat(const ChatRequest &req) = 0;          // 流式回调 onDelta / onFinished / onError
    virtual void cancel(const QString &requestId) = 0;
signals:
    void delta(const QString &requestId, const QString &text);
    void finished(const QString &requestId, const QString &fullText);
    void failed(const QString &requestId, const QString &message);
};
```

- 兼容 OpenAI Chat Completions 风格（`baseUrl / apiKey / model`），以后可扩展本地模型（Ollama / llama.cpp）适配器。
- `apiKey` 存系统凭据库（Windows Credential Manager），QSettings 只存 `baseUrl / model / 超时 / 是否启用`，不存密钥。
- 设置项（以后放设置 → 隐私与高级 → AI）：启用总开关、服务地址、模型名、API Key（凭据库）、超时、是否允许发送当前页图片、是否允许发送阅读统计、上下文页数。
- 所有 AI 请求带 `X-Mojuan-Request: <requestId>`，日志只记耗时 / token 数 / 错误码，不记正文与密钥。
- 内置助手的第一批场景按优先级：① 给当前书生成 / 润色简介；② 根据大池推荐标签（返回小池 / 大池已有标签，用户确认）；③ 当前页翻译 / 画面解释；④ 阅读统计小结。

## 8. 写库规则与一致性

- 所有写操作最终仍走现有 DAO：
  - 简介修改：`BookDao::update()`，标题为空拒绝；与界面「编辑 → 保存修改」同一条路径。
  - 标签：先按 `TagCatalog::allTagsFor(type, customGroups)` 归一；属于内置大池 → `kind="genre"`，自定义 → `kind="custom"`；重名（忽略大小写）不再重复建。
  - 收藏：`favorite_level` 夹取 0~5。
  - 小池 / 大池：只允许在应用内设置页改；外部 API 只读，避免 AI 把用户标签体系改乱。
- `PATCH` 支持 `If-Match: <updatedAt>` 乐观锁；版本不一致返回 `CONFLICT`，避免 AI 覆盖用户刚保存的内容。
- 写操作记一条应用日志（谁、改了什么字段、成功与否），不存完整正文；设置里可清空。

## 9. 安全与隐私清单

- [ ] 默认关闭；仅 `127.0.0.1`；随机端口；Bearer token；拒绝无 token / 错误 Origin 的请求。
- [ ] 请求体上限（如 256 KB）、图片接口只允许已入库页；禁止 `..`、盘符、UNC 路径注入。
- [ ] 隐私模式开启时：API 503 / `PRIVACY_MODE`，内置助手不联网。
- [ ] 写接口默认只允许读 + 提案；直接 PATCH 需用户在设置里显式开启并逐项确认。
- [ ] 不在日志 / API 里返回 API Key、token、完整本地路径（路径默认只返回文件名，需 `files.read` 与用户授权才可展开）。
- [ ] 外部 AI 客户端断开 / 撤销授权后 token 立即失效；重启应用随机端口与 token 重新生成。
- [ ] 以后接入网络模型时，在首次发送前弹窗告知会发送哪些内容（书名 / 当前页 / 正文 / 统计），用户勾选后才发送。

## 10. 代码落点规划（尚未开始）

```
src/ai/                      # 以后新建
├─ AiFacade.h/.cpp           # 统一能力入口（读、提案、写前校验）
├─ ContextBuilder.h/.cpp     # 当前阅读上下文裁剪、脱敏、token 预算
├─ LlmProvider.h/.cpp        # 出站模型抽象 + OpenAI 兼容实现
├─ AiServer.h/.cpp           # 本机 QTcpServer / QLocalServer 小型 HTTP JSON 路由
├─ AiAuth.h/.cpp             # 配对码、token、scope、凭据库
└─ ProposalStore.h/.cpp      # 待确认提案（写 SQLite 或本地 JSON 文件，看后续需要）
```

- 服务运行在独立 `QThread`，数据库连接按线程单独 `Database::open()`（与 `ImportQueue` 同一套做法），不阻塞界面。
- 单元测试以后放 `tests/ai_tests.cpp`：只测 `AiFacade` 路由 / 鉴权 / 归一 / 提案状态机，不依赖真实网络。

## 11. 分阶段实施建议（排在靠后）

1. **阶段 A（先做内部地基）**：`AiFacade` + `ContextBuilder` + 读接口单元测试（不开放网络）。
2. **阶段 B（本机 API）**：`AiServer` + 配对 / token / scope + `/health`、`/books`、`/books/{id}`、`/reading/current`、`/library/tags/catalog`。
3. **阶段 C（提案与写）**：`/proposals` + 设置页确认卡片 + 可选的受限 `PATCH`。
4. **阶段 D（出站模型 + 内置助手）**：`LlmProvider` + 设置页 AI 配置 + 简介润色 / 标签建议 / 当前页翻译。
5. **阶段 E（MCP 适配与外部客户端）**：MCP tools 映射、授权管理界面、审计日志视图。

> 以上均须在阅读窗口（第 10 / 11 步）、设置页（第 12 步）、内容源与多平台接入之后，再按“一步一审批”推进；当前阶段仅在 README 与本文件留档，不影响现有功能。
