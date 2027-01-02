# PrettyText 多租户同步重构设计

- 状态：Draft，按本文实施
- 范围：多个**独立账号**各自同步自己的日历/App 数据；不做共享、协作、成员权限
- 前提：软件尚未发布，**不保留任何向后兼容**，可以直接改表、改接口、改客户端本地库

## 实施状态

- [x] 模块 A：prettytext-server 账号/认证/邮件（`src/auth/`，已通过 `tsc --noEmit`）
- [x] 模块 B：syncdb 单库租户化 + JWT 校验（`src/auth.ts`、`store/*`、`routes/*`）
- [x] 模块 C（桌面端）：账号登录/注册/退出、按账号分本地库、token 刷新（`RemoteSyncDb` + `AuthApi.h`）
- [x] 模块 C（浏览器端）：Web 日历登录/注册/退出、token 刷新（`remote.ts`）；手填 token 表单已不再使用
- [x] 独立 Account Web App：`webapp/src/pages/account/`，桌面端由「应用 → 账户」菜单打开 `https://prettytext.localhost/account`，浏览器端部署在 `/account/`；日历只保留入口按钮与账户状态，登录表单已移出
- [x] 服务端部署：prettytext-server、syncdb 已上线；`/auth`、`/api/v1`、`/account`、`/calendar` 公网可达；双账号隔离已验证
- [x] 统一管理后台：`/admin/`（`web/admin/`，Users + Telemetry 两个 tab，复用遥测 admin 会话）；旧的 `/user-admin/`、`/telemetry-admin/` 已下线
- [x] Telemetry 归属用户：`telemetry_batches.account_id`（客户端 flush 时写入，未登录为 NULL）；查询支持 `account_id=<uuid>` / `__none__`（未登录）/ 缺省（全部），后台可按用户下拉或手输 UUID 筛选；C++ 客户端改动待本机编译
- [x] 用户管理 API：`/admin-api/v1/*`（复用遥测 admin 会话）；支持搜索/筛选/排序/分页、禁用启用、重置密码、删除账号并级联清理 syncdb 租户；含 `last_login_at` 与按 UTC 日去重的活跃天数（`account_active_days`，历史用会话时间近似回填）
- [ ] 模块 D：部署文档刷新、自动备份、配额；桌面客户端需本机 MSBuild 构建后验收

## 1. 目标与非目标

目标：

1. 用户可自助注册、验证邮箱、登录、找回密码、注销账号
2. 每个账号的数据在服务端与客户端都严格隔离
3. 同一账号多设备同步保持现有乐观版本 + 冲突重试模型
4. 服务端单库承载上千账号，运维成本不随账号数线性增长

非目标（本期不做）：

- 多人共享同一份日历/App（无 membership/ACL）
- 跨产品统一账号（遥测后台仍用现有管理员登录）
- 字段级合并 / CRDT
- 第三方 OAuth 登录（预留，不作为首版）

## 2. 总体架构

```
Desktop client (C++/WebView)            Web calendar (browser)
        │  HTTPS                                 │ HTTPS
        │  /auth/* (登录/注册/刷新)                │
        │  /api/v1/* (同步, Bearer JWT)            │
        ▼                                         ▼
                     nginx  prettytext.cc
        ┌────────────────────┴────────────────────┐
        │                                         │
        ▼                                         ▼
prettytext-server :3000                   syncdb :3103
(Express + MySQL)                         (Fastify + PostgreSQL)
- accounts / sessions                     - calendars / apps
- email tokens / outbox                   - change_log
- 签发 access/refresh token               - 校验 JWT 签名 → account_id
- 发验证/重置邮件                          - 按 account_id 过滤全部读写
        │                                         │
        ▼                                         ▼
      MySQL                                    PostgreSQL
```

| 服务 | 职责 | 存储 |
|---|---|---|
| prettytext-server | 账号、会话、邮件、token 签发；遥测/更新/dump 保持原职责 | MySQL |
| syncdb | 纯数据同步，验 JWT，按租户隔离 | PostgreSQL |
| nginx | `/auth`、`/api/v1/`（保留 gzip off）、`/telemetry` 等 | — |

职责边界：

- **账号身份只在 prettytext-server**。syncdb 不建 users 表、不查 MySQL。
- syncdb 只信任 `AUTH_JWT_SECRET` 签出的 JWT；token 里的 `sub` 就是 `account_id`。
- 邮件发送只在 prettytext-server。

## 3. 模块 A：prettytext-server（身份与账号）

### 3.1 数据表（MySQL）

```sql
accounts (
  id                CHAR(36)     PRIMARY KEY,
  email             VARCHAR(255) NOT NULL UNIQUE,
  password_hash     VARCHAR(255) NOT NULL,
  display_name      VARCHAR(128) NULL,
  status            VARCHAR(16)  NOT NULL, -- pending | active | disabled
  email_verified_at BIGINT       NULL,
  last_verify_email_sent_at BIGINT NULL, -- 最近一次发验证邮件时间（resend 冷却）
  created_at        BIGINT       NOT NULL,
  updated_at        BIGINT       NOT NULL
)

account_sessions (
  id                 CHAR(36)    PRIMARY KEY, -- 同时作为 JWT 的 sid
  account_id         CHAR(36)    NOT NULL,
  refresh_token_hash CHAR(64)    NOT NULL,    -- sha256 hex
  device_id          VARCHAR(128) NULL,
  user_agent         VARCHAR(255) NULL,
  created_at         BIGINT      NOT NULL,
  expires_at         BIGINT      NOT NULL,
  revoked_at         BIGINT      NULL,
  UNIQUE KEY uq_refresh (refresh_token_hash),
  KEY idx_sessions_account (account_id)
)

email_tokens (
  token_hash  CHAR(64)    PRIMARY KEY,       -- sha256 hex
  account_id  CHAR(36)    NOT NULL,
  purpose     VARCHAR(32) NOT NULL,          -- verify_email | reset_password
  expires_at  BIGINT      NOT NULL,
  consumed_at BIGINT      NULL,
  created_at  BIGINT      NOT NULL,
  KEY idx_email_tokens_account (account_id, purpose)
)
```

说明：

- 邮箱统一 trim + lowercase 后存储。
- 注册即置 `active`；邮箱验证暂不启用（保留 `status=pending` 作为历史状态）。
- 密码哈希格式：`scrypt$N$r$p$saltB64$hashB64`，使用 Node 内置 `crypto.scrypt`（N=16384, r=8, p=1, keylen=64）。
- refresh token 只存 sha256，明文只在签发响应里出现一次。

### 3.2 API 契约

统一前缀 `/auth`，全部返回 JSON；错误带 `request_id`。

| 方法 | 路径 | 请求 | 成功响应 | 说明 |
|---|---|---|---|---|
| POST | `/auth/register` | `{email,password,display_name?,device_id?}` | 201 `{access_token,refresh_token,expires_at,account}` | 注册成功即登录；已存在邮箱返回 409 `email_exists` |
| POST | `/auth/login` | `{email,password,device_id?}` | 200 `{access_token,refresh_token,expires_at,account}` | — |
| POST | `/auth/refresh` | `{refresh_token}` | 200 同上（轮换 refresh） | 旧 refresh 立即吊销 |
| POST | `/auth/logout` | `{refresh_token}` | 200 `{status:"ok"}` | 吊销当前会话 |
| GET | `/auth/me` | Bearer access | 200 `{id,email,display_name,email_verified,created_at}` | 客户端据此确定 accountId |
| POST | `/auth/password/forgot` | `{email}` | 202 `{status:"ok"}` | 无论邮箱是否存在都返回相同结果 |
| POST | `/auth/password/reset` | `{token,new_password}` | 200 `{status:"ok"}` | 成功后吊销该账号全部会话 |
| DELETE | `/auth/account` | Bearer access + `{password}` | 200 `{status:"ok"}` | 删除 prettytext-server 账号，并调用 syncdb 删除租户数据 |

`account` 对象：`{id, email, display_name, email_verified}`。

### 3.3 凭据与 token

- **access token**：JWT HS256，2 小时。claims：`{sub: accountId, sid: sessionId, iss:"prettytext", aud:"prettytext-api", iat, exp}`
- **refresh token**：32 字节随机，30 天，存 sha256；刷新时**轮换**（旧会话标记 revoked，新会话插入）
- **注销/改密**：吊销该账号全部会话；access token 最多再存活 2 小时（syncdb 不查会话，这是明确取舍）
- **JWT 算法选择**：v1 用 HS256 + 两个服务共享 `AUTH_JWT_SECRET`。理由：只有两个第一方服务，密钥分发最简单；将来若有第三方验证方，再升级为 RS256 + JWKS。
- **密码哈希**：scrypt，随机 16 字节 salt，constant-time 比较。

### 3.4 邮件

- 抽象：`Mailer.send({to,subject,text,html})`
- 生产：`ResendMailer`，`POST https://api.resend.com/emails`，`Authorization: Bearer <AUTH_MAIL_API_KEY>`
- 开发/测试：`ConsoleMailer`，只把收件人、主题、验证链接打到日志
- 发信域名：验证 `notify.prettytext.cc`（SPF/DKIM/DMARC），发件人 `PrettyText <no-reply@prettytext.cc>`
- 首次上线使用 Resend Pro（$20/月，50,000 封）；免费档每天 100 封，集中注册会撞顶
- 失败处理：注册/找回密码**不因发信失败而失败**；记录 `LOG`/console 错误，提供重发入口；Phase 2 增加 `mail_outbox` 表 + 重试 worker
- 链接：`${AUTH_WEB_BASE_URL}/auth/verify?token=...` 与 `${AUTH_WEB_BASE_URL}/auth/reset?token=...`

### 3.5 配置（prettytext-server/.env）

```ini
AUTH_JWT_SECRET=<32+ 字节随机串，与 syncdb 相同>
AUTH_ACCESS_TTL_SECONDS=7200
AUTH_REFRESH_TTL_SECONDS=2592000
AUTH_MAIL_PROVIDER=resend          # resend | console
AUTH_MAIL_API_KEY=re_xxx
AUTH_MAIL_FROM=PrettyText <no-reply@prettytext.cc>
AUTH_WEB_BASE_URL=https://prettytext.cc
AUTH_SYNC_API_URL=http://127.0.0.1:3103/api/v1   # 注销账号时级联删除租户数据
AUTH_RATE_LIMIT_PER_MINUTE=30      # 单 IP + 单路由
```

生产环境缺少 `AUTH_JWT_SECRET` 直接启动失败；开发环境允许临时随机值并打印警告。

### 3.6 安全

- 注册/登录/找回密码按 IP + 路由做内存滑动窗口限流（单实例；多实例时换 Redis）
- 登录失败不区分“邮箱不存在/密码错误”
- 找回密码永远返回 202，避免账号枚举
- 邮件 token 30 分钟有效、单次使用、只存哈希（当前仅用于重置密码）
- 邮箱验证暂不启用：注册即激活账号并签发会话
- 含 token 的页面返回 `Cache-Control: no-store` + `Referrer-Policy: no-referrer`；token 注入 `<script>` 前做 `<`/`>`/`&` 转义，避免 `</script>` 截断导致 XSS
- 日志不打印密码、token、refresh token
- 账号删除需要再次输入密码

## 4. 模块 B：syncdb（租户隔离）

### 4.1 数据模型

所有业务表与 change_log 增加 `account_id TEXT NOT NULL`（首版可用 UUID 字符串）。

- 业务表主键从 `(id)` 改为 `(account_id, id)`
- `change_log` 唯一键从 `(client_change_id)` 改为 `(account_id, client_change_id)`
- 索引：
  - `(account_id, seq)` —— 支撑 `/changes?since=`
  - `(account_id, entity_table, entity_id)`
- `seq` 保持全局自增（顺序语义不变），但 `latestSeq()` 取该账号的 `MAX(seq)`

`SYNCED_TABLES` 仍为 `['calendars','apps']`。

### 4.2 认证

- 删除 `AUTH_TOKENS` 静态映射与 `accountId` 兜底 `default`
- Fastify `preHandler`：`/api/v1/health` 免鉴权；其余校验 Bearer JWT 签名、`exp`、`iss/aud`，把 `sub` 写入 `req.accountId`
- 校验失败 401 `unauthorized`；不做 introspection（不查 MySQL）
- 配置：`AUTH_JWT_SECRET`（与 prettytext-server 相同）

### 4.3 存储层改造

`Store` 接口从“按账号一个 Store”改为“单 Store + 按租户作用域”：

```ts
interface Store {
  migrate(): Promise<void>;
  transaction<T>(accountId: string, fn: (tx: Tx) => Promise<T>): Promise<T>;
  read<T>(accountId: string, fn: (tx: Tx) => Promise<T>): Promise<T>;
}
```

`PgTx` / `SqliteTx` 构造时绑定 `accountId`，所有 SQL 自动带 `WHERE account_id = ?`：

| 方法 | 改造 |
|---|---|
| `lockEntity` | advisory lock key 变成 `accountId:table:id` |
| `getRowForUpdate` | `WHERE account_id=$1 AND id=$2` |
| `getAncestorIds` / `getDepth` | 递归 CTE 每层都带 account_id |
| `applyAcceptedRow` | INSERT 带 account_id；`ON CONFLICT (account_id, id)` |
| `appendChangeLog` | 写入 account_id |
| `findProcessed` | `WHERE account_id=$1 AND client_change_id=$2` |
| `listChanges` | `WHERE account_id=$1 AND seq>$2` |
| `latestSeq` | `MAX(seq) WHERE account_id=$1` |
| `listRows` | `WHERE account_id=$1` |

`StoreResolver` 删除按账号缓存 Store/连接池的逻辑，只保留一个 Store 和一次全局 migrate。

### 4.4 路由与账号删除

- `/push`、`/changes`、`/snapshot` 请求体**保持不变**，账号来自 JWT
- 新增 `DELETE /api/v1/account`：用调用者的 access token 鉴权，事务内删除该 `account_id` 在 `calendars/apps/change_log` 的全部行
- prettytext-server 的 `DELETE /auth/account` 在本地删除后，用同一条 access token 调用该端点

### 4.5 迁移

无历史数据，直接：

1. `MIGRATION_VERSION` 从 2 升到 3
2. 三张表重建为带 `account_id` 的新结构
3. 删除 `DATABASE_URL_TEMPLATE`、`SQLITE_PATH_TEMPLATE`、`AUTH_TOKENS` 配置
4. 测试数据只保留 SQLite `:memory:`

## 5. 模块 C：客户端

### 5.1 配置与凭据

配置从 `{serverUrl, authToken}` 扩为：

```
sync.server_url
sync.account_id
sync.access_token
sync.refresh_token
sync.access_expires_at
```

- 桌面端：access/refresh token 存入 `prettyutils.db3`；DPAPI（`CryptProtectData`）加密作为下一轮加固项
- Web：当前存 localStorage（按账号覆盖）；后续可换 httpOnly + Secure + SameSite cookie
- 账号切换、退出登录时更新上述键

### 5.2 本地库隔离

- 本地 SQLite 文件按账号命名：`remote_sync_<accountId>.db`（账号 id 是 UUID，可直接做文件名）
- `sync_state` 的 cursor、device_id、outbox 天然属于该账号
- **禁止**跨账号复用同一个库文件；这是当前代码最危险的串数据点

### 5.3 切换流程

```
登录成功
  → 停后台 sync
  → 关闭当前 client
  → 打开 remote_sync_<newAccount>.db
  → 持久化新配置
  → 启动后台 sync
  → 通知页面 reload
```

退出登录：停后台 → 关闭 client → 保留本地库（下次登录继续）→ 清空内存中的 token。

### 5.4 token 刷新

- 后台同步遇到 401：用 refresh token 调 `/auth/refresh`，成功则更新配置并重试本轮一次；失败则停止后台并发出 `authRequired` 事件
- 刷新必须串行，避免多个并发 401 触发多次轮换
- access token 过期时间提前 60 秒视为过期

### 5.5 UI

- 日历页左侧栏（桌面 + Web 共用）：未登录显示“登录 / 注册”，已登录显示邮箱与“退出”
- 注册：邮箱 + 密码 + 确认密码；注册成功后直接进入已登录状态
- 忘记密码：邮箱 → 提示查收邮件
- 桌面端通过原生桥接调用 `/auth/*`（避免本地页面跨域）；Web 端直接 fetch
- 现有“服务器地址 + 访问令牌”手填框删除，改为账号登录

### 5.6 错误处理

| HTTP | 客户端行为 |
|---|---|
| 401 | 尝试 refresh；失败则清 token、提示重新登录 |
| 409 `email_exists` | 注册页提示“邮箱已注册，去登录” |
| 429 | 提示稍后再试，显示 Retry-After |

## 6. 模块 D：部署与运维

- nginx 增加 `location /auth` → `127.0.0.1:3000`（与 /telemetry 同一个上游）；`/api/v1/` 保持 `gzip off`
- prettytext-server 与 syncdb 的 `.env` 使用同一个 `AUTH_JWT_SECRET`
- MySQL：新增三张表由 `AccountStore.migrate()` 创建
- PostgreSQL：`MIGRATION_VERSION=3`，首次启动建新表
- 备份：`mysqldump` + `pg_dump` 每日 cron；单库一次 dump 覆盖全部租户
- 配额：`MAX_BATCH`、`MAX_LIMIT` 保留；Phase 2 增加每账号行数 / change_log 条数上限
- 日志：每行带 `account_id` 与 `request_id`，不打印 token
- 监控：`/health`（两服务）、`/auth/health`；邮件失败率单独计数

## 7. 测试计划

自动化（syncdb，`npm test`）：

1. A、B 两个账号：A push 后 B 的 `/changes?since=0` 为空
2. B 的 `/snapshot` 只返回 B 的行
3. 相同 `client_change_id` 在两个账号下互不影响
4. 跨账号 `entity_id` 不存在覆盖
5. 无 token / 过期 token / 错误签名 → 401
6. 删除账号后所有表不再有该 account_id

自动化（prettytext-server，Phase 1 加）：

1. 注册 → 验证 → 登录 → refresh 轮换 → 旧 refresh 失效
2. 错误密码、未验证邮箱、重复注册
3. 找回密码 token 单次使用、过期失效
4. 注销后 token 失效

客户端手工：

1. A 登录产生未推送变更 → 退出 → B 登录 → B 不收到 A 的 outbox
2. 切回 A → cursor 与本地数据恢复
3. 同账号两台设备并发编辑 → 冲突重试符合预期
4. 断网、401、token 过期、refresh 失败的表现

## 8. 实施顺序

1. **A：prettytext-server 账号/认证/邮件**（本次先做）
2. **B：syncdb 租户化 + JWT 校验 + 测试**
3. **C：客户端本地库隔离 + 登录 UI + token 刷新**
4. **D：nginx/env/备份/验收**

## 9. 验收标准

- 任意两个账号之间，服务端与客户端数据零交叉
- 新用户从注册到看到自己的日历，全程不需要手工填 token
- 同账号多设备 5 秒内看到对方改动，冲突行为与当前一致
- 关闭邮件服务时注册仍能返回成功（账号 pending），恢复后可重发验证
- 单库可承载 1000+ 账号，连接池不随账号数增长
