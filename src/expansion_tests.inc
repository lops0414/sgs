// Expansion tests (included inside sgs::selftest in main_cli.cpp). No external dependencies.

int optionIndexContaining(const ActionRequest& req, const std::string& needle) {
    for (std::size_t i = 0; i < req.options.size(); ++i) {
        if (req.options[i].find(needle) != std::string::npos) return static_cast<int>(i);
    }
    return -1;
}

int optionIndexByCard(const ActionRequest& req, int card) {
    for (std::size_t i = 0; i < req.optionCards.size(); ++i) {
        if (req.optionCards[i] == card) return static_cast<int>(i);
    }
    return -1;
}

void pickOption(ActionResponse& resp, int idx) {
    resp.type = ResponseType::Choose;
    resp.option = idx;
}

const ActionOption* findSkillOption(const ActionRequest& req, const std::string& skillId) {
    for (const ActionOption& s : req.skills) {
        if (s.skillId == skillId) return &s;
    }
    return nullptr;
}

void testExpansionPacks() {
    section("9a. 扩展包原语：GameConfig 风火林山开关（默认 57 将 / 分开关闭）");
    GameConfig none{};
    none.expansionMask = 0;
    Engine stdOnly(none);
    checkInt("关闭全部扩展包：仅 25 标准武将", static_cast<int>(stdOnly.generalIds().size()), 25);
    check(stdOnly.findGeneral("xiahouyuan") < 0 && stdOnly.findGeneral("zuoci") < 0, "关闭扩展包后风/山武将未注册");
    struct PackCase { const char* name; unsigned bit; int count; const char* first; const char* absent; };
    const PackCase cases[] = {
        {"风", ExpansionWind, 33, "xiahouyuan", "dianwei"},
        {"火", ExpansionFire, 33, "dianwei", "xuhuang"},
        {"林", ExpansionForest, 33, "xuhuang", "zhanghe"},
        {"山", ExpansionMountain, 33, "zhanghe", "xiahouyuan"},
    };
    for (const PackCase& pc : cases) {
        GameConfig cfg{};
        cfg.expansionMask = pc.bit;
        Engine e(cfg);
        checkImpl(static_cast<int>(e.generalIds().size()) == pc.count && e.findGeneral(pc.first) >= 0 && e.findGeneral(pc.absent) < 0,
                  std::string("单独开启") + pc.name + "包：注册 8 名该包武将", "count=" + std::to_string(e.generalIds().size()));
    }
    Engine all(GameConfig{});
    checkInt("默认全开：标准25+风8+火8+林8+山8 = 57 将", static_cast<int>(all.generalIds().size()), 57);
    const char* ids32[] = {"xiahouyuan","caoren","huangzhong","weiyan","xiaoqiao","zhoutai","zhangjiao","yuji",
        "dianwei","xunyu","wolong","pangtong","taishici","pangde","yuanshao","yanliangwenchou",
        "xuhuang","caopi","menghuo","zhurong","sunjian","lusu","dongzhuo","jiaxu",
        "zhanghe","dengai","jiangwei","liushan","sunce","zhangzhaozhanghong","zuoci","caiwenji"};
    bool all32 = true;
    for (const char* id : ids32) if (all.findGeneral(id) < 0) all32 = false;
    check(all32, "默认注册包含风火林山全部 32 名武将 ID");
}

void testFlipAndLoseHp() {
    section("9b. 底层原语：翻面跳过整个回合 / 体力流失独立于伤害链");
    {
        Pool pool;
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        ScenarioSeat s0 = makeSeat("sunquan", Role::Lord, 4, {filler});
        s0.turnedOver = true;
        setup.seats = {s0, makeSeat("zhangfei", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "翻面场景可加载");
        bool reachedSeat1 = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse&) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) { reachedSeat1 = true; return false; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        checkImpl(dr.ok && dr.stopped && reachedSeat1 && snap.currentPlayer == 1 && snap.turnNumber == 2, "背面朝上角色回合被直接跳过，轮到 seat1（第2回合）", "turn=" + std::to_string(snap.turnNumber));
        check(!snap.players[0].turnedOver && snap.players[0].hand.size() == 1, "跳过回合时翻回正面，且不摸牌/不使用牌");
    }
    {
        Pool pool;
        const int low = pool.takeIf([](const Card& c) { return c.rank == 1; });
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        ScenarioSeat guo = makeSeat("guojia", Role::Rebel, 4, {filler});
        guo.chained = true;
        setup.seats = {makeSeat("jiaxu", Role::Lord, 3, {low}), guo};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "乱武体力流失场景可加载");
        bool usedLuanwu = false;
        bool choseLose = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!usedLuanwu) {
                    const ActionOption* sk = findSkillOption(req, "luanwu");
                    if (!sk) return false;
                    applyOption(*sk, resp);
                    usedLuanwu = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "luanwu_choice") {
                pickOption(resp, optionIndexContaining(req, "失去1点体力"));
                choseLose = true;
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        const std::vector<RenderEvent> events = engine.drainEvents();
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && usedLuanwu && choseLose, "乱武令郭嘉选择失去1点体力，流程正常停止");
        checkInt("体力流失：郭嘉（3体力上限）3→2", snap.players[1].hp, 2);
        checkInt("体力流失不触发卖血技【遗计】（手牌不增加）", snap.players[1].handCount, 1);
        checkInt("体力流失不产生 Damage 事件", countEvent(events, RenderEventType::Damage), 0);
        check(snap.players[1].chained, "体力流失不触发连环、不重置横置状态");
        check(engine.isLimitedUsed(0, "luanwu"), "限定技【乱武】已标记为发动过");
        check(!containsId(snapshotHandIds(snap, 1), filler) == false, "郭嘉原手牌保留");
    }
}

void testWindShensuJushou() {
    section("9c. 风·夏侯渊神速（两段跳阶段+无距离杀）/ 曹仁据守（摸3翻面）");
    {
        Pool pool;
        const int horse = pool.take(CardType::ChiTu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("xiahouyuan", Role::Lord, 4, {}, {horse}), makeSeat("zhangfei", Role::Rebel, 4, {}),
                       makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.firstSeat = 0;
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "神速场景可加载");
        bool firstUsed = false, secondUsed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0) {
                if (req.purpose == "shensu1" || req.purpose == "shensu2") {
                    pickOption(resp, 0);
                    if (req.purpose == "shensu1") firstUsed = true; else secondUsed = true;
                    return true;
                }
                if (req.purpose == "shensu_equip") {
                    pickOption(resp, optionIndexByCard(req, horse));
                    return true;
                }
                if (req.purpose == "shensu_target") {
                    pickOption(resp, 0);
                    return true;
                }
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && firstUsed && secondUsed, "神速两段效果均被询问并选择发动");
        checkInt("神速两次视为使用【杀】命中张飞：体力 4→2", snap.players[1].hp, 2);
        check(snap.players[0].equips.empty() && snap.players[0].hand.empty(), "神速②弃置装备区坐骑，且跳过摸牌阶段未摸牌");
        check(snap.currentPlayer == 1, "发动神速跳过出牌阶段，直接轮到 seat1");
        check(hasTextContaining(events, "神速") && countEvent(events, RenderEventType::Damage) == 2, "神速事件与2次伤害结算正确");
    }
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 12);
        ScenarioSetup setup;
        setup.seats = {makeSeat("caoren", Role::Lord, 4, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "据守场景可加载");
        int seat1Turns = 0;
        bool jushouAsked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 0) { resp.type = ResponseType::EndPlay; return true; }
                if (req.player == 1) {
                    ++seat1Turns;
                    if (seat1Turns <= 1) { resp.type = ResponseType::EndPlay; return true; }
                    return false;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "jushou") {
                jushouAsked = true;
                pickOption(resp, 0);
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && jushouAsked && seat1Turns == 2, "据守发动后回到 seat1 第二次出牌阶段（seat0 翻面回合被跳过）");
        checkInt("曹仁据守：摸牌阶段2张 + 据守3张 = 5张手牌", snap.players[0].handCount, 5);
        check(!snap.players[0].turnedOver, "曹仁跳过被翻面的那个回合后已翻回正面");
        checkImpl(snap.turnNumber == 4 && hasTextContaining(events, "跳过整个回合"), "回合计数包含被跳过的曹仁回合（turn=4）", "turn=" + std::to_string(snap.turnNumber));
    }
}

void testWindLiegongKuanggu() {
    section("9d. 风·黄忠烈弓（手牌条件不可闪）/ 魏延狂骨（距离1伤害回血）");
    auto runLiegong = [](bool shouldBlock) {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int shan = pool.take(CardType::Shan);
        const int extra = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("huangzhong", Role::Lord, 4, {sha}, {}, {}),
                       makeSeat("zhangfei", Role::Rebel, 4, shouldBlock ? std::vector<int>{shan} : std::vector<int>{shan, extra})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "烈弓场景可加载"); return; }
        bool shanAsked = false;
        bool shaPlayed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!shaPlayed) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    shaPlayed = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
                shanAsked = true;
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {shan};
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && shaPlayed, std::string("烈弓场景结算完成（") + (shouldBlock ? "不可闪" : "可闪") + "）");
        if (shouldBlock) {
            check(!shanAsked && snap.players[1].hp == 3, "烈弓条件成立（手牌1≤攻击范围1）：张飞不能使用【闪】，受到1点伤害");
            check(hasTextContaining(events, "烈弓"), "战报记录烈弓生效");
        } else {
            check(shanAsked && snap.players[1].hp == 4 && containsId(snapshotHandIds(snap, 1), extra), "烈弓条件不成立（手牌2）：张飞可打出闪，伤害被抵消且另一手牌保留");
        }
    };
    runLiegong(true);
    runLiegong(false);
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("weiyan", Role::Lord, 3, {sha}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "狂骨场景可加载"); return; }
        bool phase = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!phase) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    phase = true;
                    return true;
                }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && phase, "狂骨场景结算完成");
        check(snap.players[1].hp == 3 && snap.players[0].hp == 4, "魏延对距离1张飞造成1点伤害后【狂骨】回复1点体力（3→4）");
        check(countEvent(events, RenderEventType::Skill) > 0 && hasTextContaining(events, "回复"), "战报记录狂骨回血");
    }
}


void testWindXiaoqiaoZhoutai() {
    section("9e. 风·小乔天香/红颜 / 周泰不屈（不同点数存活、同点数濒死、回血弃牌）");
    {
        Pool pool;
        const int heartCard = pool.take(CardType::Tao, Suit::Heart);
        const int filler = pool.take(CardType::Sha, Suit::Spade);
        const int sha = pool.take(CardType::Sha, Suit::Club);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("xiaoqiao", Role::Lord, 3, {heartCard, filler}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "天香场景可加载");
        bool played = false, chooseTarget = false, chooseHeart = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") { resp.type = ResponseType::Pass; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "tianxiang_target") {
                pickOption(resp, optionIndexContaining(req, "张飞"));
                chooseTarget = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "tianxiang_card") {
                resp.type = ResponseType::Choose;
                resp.cardIds = {heartCard};
                chooseHeart = true;
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && chooseTarget && chooseHeart, "天香流程：弃红桃并选择其他角色转移伤害");
        checkInt("伤害转移给小乔以外角色后小乔本体体力不变（3）", snap.players[0].hp, 3);
        checkInt("张飞作为天香接收者受到1点伤害（4→3）", snap.players[1].hp, 3);
        check(!containsId(snapshotHandIds(snap, 0), heartCard) && containsId(snapshotHandIds(snap, 0), filler), "红桃手牌被弃置，另一张手牌保留");
        check(hasTextContaining(events, "天香"), "战报记录天香");
    }
    {
        Pool pool;
        const int spadeSha = pool.take(CardType::Sha, Suit::Spade);
        const int renwang = pool.take(CardType::RenWangDun);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("xiaoqiao", Role::Lord, 3, {spadeSha}), makeSeat("zhangfei", Role::Rebel, 4, {}, {renwang})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "红颜场景可加载");
        check(engine.effectiveSuit(0, engine.card(spadeSha)) == Suit::Heart, "红颜：小乔手牌中的黑桃牌 effectiveSuit 视为红桃");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", spadeSha, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && snap.players[1].hp == 3, "黑桃【杀】经红颜视为红桃，不被【仁王盾】黑色杀无效，造成1点伤害");
        check(countEvent(events, RenderEventType::Nullify) == 0, "红颜令黑桃杀对仁王盾有效");
    }
    {
        Pool pool;
        const int tao1 = pool.take(CardType::Tao);
        const int tao2 = pool.take(CardType::Tao);
        const int sha1 = pool.take(CardType::Sha);
        const int sha2 = pool.take(CardType::Sha);
        const int crossbow = pool.take(CardType::ZhugeLianNu);
        const int r3 = pool.takeIf([](const Card& c) { return c.rank == 3; });
        const int r5 = pool.takeIf([](const Card& c) { return c.rank == 5; });
        const int d0 = pool.take(CardType::Shan);
        const int d1 = pool.take(CardType::Shan);
        const int d4 = pool.take(CardType::Shan);
        const int d5 = pool.take(CardType::Shan);
        const std::vector<int> deck = {d0, d1, r3, r5, d4, d5};
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhoutai", Role::Lord, 1, {tao1, tao2}), makeSeat("zhangfei", Role::Rebel, 4, {sha1, sha2}, {crossbow})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "不屈不同点数场景可加载");
        int shaStep = 0;
        int taoStep = 0;
        bool sawBuquSurvive = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1) {
                    if (shaStep == 0) {
                        const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha1, {0});
                        if (!opt) return false;
                        applyOption(*opt, resp);
                        ++shaStep;
                        return true;
                    }
                    if (shaStep == 1) {
                        const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha2, {0});
                        if (!opt) return false;
                        applyOption(*opt, resp);
                        ++shaStep;
                        return true;
                    }
                    resp.type = ResponseType::EndPlay;
                    return true;
                }
                if (req.player == 0) {
                    if (taoStep == 0) {
                        const ActionOption* opt = findPlayAction(req, CardType::Tao, "", tao1);
                        if (!opt) return false;
                        applyOption(*opt, resp);
                        ++taoStep;
                        return true;
                    }
                    if (taoStep == 1) {
                        const ActionOption* opt = findPlayAction(req, CardType::Tao, "", tao2);
                        if (!opt) return false;
                        applyOption(*opt, resp);
                        ++taoStep;
                        return true;
                    }
                    return false;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "tao_self") return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        sawBuquSurvive = hasTextContaining(events, "不进入濒死");
        check(dr.ok && dr.stopped && shaStep == 2 && taoStep == 2 && sawBuquSurvive, "不屈：连续两张不同点数不屈牌存活，随后使用两张桃回复体力");
        check(snap.players[0].alive && snap.players[0].hp == 1, "周泰最终存活且体力回复至1");
        check(engine.pileCount(0, "不屈") == 0 && snap.players[0].piles.empty(), "回血后多余不屈牌全部弃置，武将牌上牌堆移除");
        check(containsId(snapshotHandIds(snap, 0), d4) && containsId(snapshotHandIds(snap, 0), d5), "周泰摸牌阶段正常获得牌");
        check(countEvent(events, RenderEventType::Dying) == 0, "点数不同的不屈结算不进入濒死");
    }
    {
        Pool pool;
        const int sha1 = pool.take(CardType::Sha);
        const int sha2 = pool.take(CardType::Sha);
        const int crossbow = pool.take(CardType::ZhugeLianNu);
        const int r3a = pool.takeIf([](const Card& c) { return c.rank == 3; });
        const int r3b = pool.takeIf([](const Card& c) { return c.rank == 3; });
        const int d0 = pool.take(CardType::Shan);
        const int d1 = pool.take(CardType::Shan);
        const std::vector<int> deck = {d0, d1, r3a, r3b};
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhoutai", Role::Lord, 1, {}), makeSeat("zhangfei", Role::Rebel, 4, {sha1, sha2}, {crossbow})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "不屈同点数场景可加载");
        int shaStep = 0;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (shaStep == 0) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha1, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    ++shaStep;
                    return true;
                }
                if (shaStep == 1) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha2, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    ++shaStep;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "tao_self") {
                resp.type = ResponseType::Pass;
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && shaStep == 2, "同点数不屈：两张杀结算完成");
        check(!snap.players[0].alive && engine.finished(), "不屈出现同点数时进入濒死，无桃救援后阵亡");
        check(hasTextContaining(events, "相同点数") && countEvent(events, RenderEventType::Dying) >= 1, "战报记录不屈同点数并触发濒死事件");
    }
}


void testWindZhangjiaoYuji() {
    section("9f. 风·张角雷击/鬼道/黄天 / 于吉蛊惑（红桃真牌、非红桃真牌、假牌质疑与否）");
    {
        Pool pool;
        const int shan = pool.take(CardType::Shan);
        const int sha = pool.take(CardType::Sha);
        const int spadeJudge = pool.take(CardType::Sha, Suit::Spade);
        const int d0 = pool.take(CardType::Shan);
        const int d1 = pool.take(CardType::Shan);
        const std::vector<int> deck = {d0, d1, spadeJudge, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangjiao", Role::Lord, 3, {shan}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "雷击场景可加载");
        bool played = false, shanUsed = false, asked = false, targetChosen = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp);
                    played = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") {
                resp.type = ResponseType::RespondCard;
                resp.cardIds = {shan};
                shanUsed = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "leiji") {
                pickOption(resp, optionIndexContaining(req, "发动"));
                asked = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "leiji_target") {
                pickOption(resp, optionIndexContaining(req, "张飞"));
                targetChosen = true;
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && shanUsed && asked && targetChosen, "张角使用【闪】后发动雷击并选择目标");
        checkInt("雷击判定为黑桃：张飞受到2点雷电伤害（4→2）", snap.players[1].hp, 2);
        checkInt("张角使用闪抵消杀，体力保持3", snap.players[0].hp, 3);
        check(hasTextContaining(events, "雷击") && countEvent(events, RenderEventType::Damage) == 1, "雷击仅造成1次2点雷电伤害事件");
        bool thunder = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Damage && ev.value == 2 && ev.value2 == static_cast<int>(DamageNature::Thunder)) thunder = true;
        check(thunder, "雷击伤害属性为雷电且数值=2");
    }
    {
        Pool pool;
        const int black = pool.take(CardType::Sha, Suit::Spade);
        const int oldJudge = pool.take(CardType::Shan, Suit::Heart);
        const int lebu = pool.take(CardType::LeBuSiShu);
        const std::vector<int> deck = {oldJudge, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangjiao", Role::Lord, 3, {black}), makeSeat("zhangfei", Role::Rebel, 4, {}, {}, {lebu})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "鬼道场景可加载");
        bool asked = false, picked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guidao") {
                asked = true;
                pickOption(resp, 0);
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guidao_card") {
                picked = true;
                pickOption(resp, optionIndexByCard(req, black));
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && asked && picked, "鬼道在判定牌生效前询问并打出黑色牌替换");
        check(containsId(snapshotHandIds(snap, 0), oldJudge) && !containsId(snapshotHandIds(snap, 0), black), "鬼道获得原判定牌（红桃）且黑色替换牌离开手牌");
        check(snapshotJudgeIds(snap, 1).empty(), "张飞判定区乐不思蜀结算完毕离开判定区");
        check(hasTextContaining(events, "鬼道"), "战报记录鬼道替换判定牌");
    }
    {
        Pool pool;
        const int shan = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangjiao", Role::Lord, 3, {}), makeSeat("huatuo", Role::Rebel, 3, {shan})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "黄天场景可加载");
        bool used = false, gave = false, offeredAgain = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                const ActionOption* sk = findSkillOption(req, "huangtian");
                if (sk && !used) {
                    applyOption(*sk, resp);
                    used = true;
                    return true;
                }
                if (used && !sk) {
                    offeredAgain = true;
                    return false;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "huangtian_card") {
                resp.type = ResponseType::Choose;
                resp.cardIds = {shan};
                gave = true;
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && gave && offeredAgain, "群雄角色华佗出牌阶段可发动黄天交【闪】，同一阶段不再显示");
        check(containsId(snapshotHandIds(snap, 0), shan) && !containsId(snapshotHandIds(snap, 1), shan), "【闪】由华佗交给主公张角");
    }

    auto runGuhuo = [](int mode) {
        // 0 = 红桃真无中生有被质疑；1 = 非红桃真杀被质疑；2 = 假杀被质疑；3 = 假杀无人质疑。
        Pool pool;
        const int physical = mode == 0 ? pool.take(CardType::WuZhongShengYou, Suit::Heart)
                           : mode == 1 ? pool.take(CardType::Sha, Suit::Spade)
                                       : pool.take(CardType::Tao, Suit::Diamond);
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = {filler, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan),
                                       pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("yuji", Role::Lord, 3, {physical}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "蛊惑场景可加载"); return; }
        bool used = false, declaredOk = false, cardOk = false, targetOk = false, questionOk = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "guhuo");
                    if (!sk) return false;
                    applyOption(*sk, resp);
                    used = true;
                    return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guhuo_declare") {
                const int idx = optionIndexContaining(req, mode == 0 ? "无中生有" : "声明为【杀】");
                if (idx < 0) return false;
                pickOption(resp, idx);
                declaredOk = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "guhuo_card") {
                resp.type = ResponseType::Choose;
                resp.cardIds = {physical};
                cardOk = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guhuo_target") {
                pickOption(resp, 0);
                targetOk = true;
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "guhuo_question") {
                const int idx = mode == 3 ? optionIndexContaining(req, "不质疑") : optionIndexContaining(req, "质疑");
                pickOption(resp, idx);
                questionOk = true;
                return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        const bool flow = dr.ok && dr.stopped && used && declaredOk && cardOk && questionOk && (mode == 0 || targetOk);
        const std::string tag = mode == 0 ? "红桃真牌被质疑仍结算" : mode == 1 ? "非红桃真牌被质疑作废" : mode == 2 ? "假牌被质疑作废并令质疑者摸牌" : "假牌无人质疑按声明结算";
        check(flow, "蛊惑流程完成：" + tag);
        if (mode == 0) {
            checkImpl(snap.players[1].hp == 3 && snapshotHandIds(snap, 0).size() == 4, "红桃真无中生有：质疑者张飞失去1点体力仍结算，于吉摸2张牌", "hp=" + std::to_string(snap.players[1].hp) + " hand=" + std::to_string(snapshotHandIds(snap, 0).size()));
            check(hasTextContaining(events, "仍然进行结算") && !containsId(snapshotHandIds(snap, 0), physical), "红桃真牌进入正常结算并置入弃牌堆");
        } else if (mode == 1) {
            check(snap.players[1].hp == 3 && countEvent(events, RenderEventType::Damage) == 0, "非红桃真杀：质疑者失去1点体力，但牌不结算、无伤害");
            check(containsId(snapshotDiscardIds(snap), physical) && !containsId(snapshotHandIds(snap, 0), physical), "被质疑的非红桃真牌置入弃牌堆");
        } else if (mode == 2) {
            check(snap.players[1].hp == 4 && snap.players[1].handCount == 1, "假牌被质疑：不造成伤害，质疑者张飞摸1张牌");
            check(countEvent(events, RenderEventType::Damage) == 0 && hasTextContaining(events, "质疑为假"), "假蛊惑终止结算，记录质疑为假");
        } else {
            check(snap.players[1].hp == 3 && snap.players[1].handCount == 0 && countEvent(events, RenderEventType::Damage) == 1, "无人质疑：假牌按声明的【杀】结算，对张飞造成1点伤害且不摸牌");
            check(hasTextContaining(events, "无人质疑"), "战报记录无人质疑按声明结算");
        }
    };
    runGuhuo(0);
    runGuhuo(1);
    runGuhuo(2);
    runGuhuo(3);
}


void testFireGenerals() {
    section("9g. 火·典韦强袭 / 荀彧驱虎节命 / 卧龙八阵火计看破 / 庞统连环涅槃");
    {
        Pool pool;
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("dianwei", Role::Lord, 4, {filler}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "强袭场景可加载");
        bool used = false, costChosen = false, targetChosen = false, targetListed = false, secondTargetAsked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "qiangxi");
                    if (!sk || sk->targetIds != std::vector<int>({1}) || sk->minTargets != 1 || sk->maxTargets != 1) return false;
                    targetListed = true;
                    resp.type = ResponseType::UseSkill; resp.skillId = "qiangxi"; resp.targetIds = {1}; resp.cardIds = {};
                    used = true; targetChosen = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiangxi_target") { secondTargetAsked = true; return false; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiangxi_cost") {
                pickOption(resp, optionIndexContaining(req, "失去1点体力")); costChosen = true; return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && costChosen && targetChosen && targetListed && !secondTargetAsked, "强袭：出牌选项预置合法目标，UseSkill 单步带目标提交后仅询问代价并结算");
        check(snap.players[0].hp == 3 && snap.players[1].hp == 3, "典韦失去1体力（4→3），对攻击范围内张飞造成1点伤害（4→3）");
        check(findSkillOption(*engine.pendingRequest(), "qiangxi") == nullptr, "强袭出牌阶段限一次，本回合不再列为可用技能");
    }
    {
        auto runQuhu = [](bool win) {
            Pool pool;
            const int high = pool.takeIf([](const Card& c) { return c.rank == 13; });
            const int low = pool.takeIf([](const Card& c) { return c.rank == 1; });
            const int filler = pool.take(CardType::Shan);
            const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
            ScenarioSetup setup;
            setup.seats = {makeSeat("xunyu", Role::Lord, 3, {win ? high : low, filler}),
                           makeSeat("zhangfei", Role::Rebel, 4, {win ? low : high}),
                           makeSeat("zhaoyun", Role::Renegade, 4, {})};
            setup.deck = deck;
            Engine engine(GameConfig{});
            if (!engine.beginScenario(setup)) { check(false, "驱虎场景可加载"); return; }
            bool used = false, first = false, second = false, victimChosen = false, targetListed = false, secondTargetAsked = false;
            const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
                if (req.kind == RequestKind::PlayAction && req.player == 0) {
                    if (!used) {
                        const ActionOption* sk = findSkillOption(req, "quhu");
                        if (!sk || sk->targetIds != std::vector<int>({1}) || sk->minTargets != 1 || sk->maxTargets != 1) return false;
                        targetListed = true;
                        resp.type = ResponseType::UseSkill; resp.skillId = "quhu"; resp.targetIds = {1}; resp.cardIds = {};
                        used = true; return true;
                    }
                    return false;
                }
                if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "quhu_target") { secondTargetAsked = true; return false; }
                if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "pindian_initiator") {
                    resp.type = ResponseType::Choose; resp.cardIds = {win ? high : low}; first = true; return true;
                }
                if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "pindian_target") {
                    resp.type = ResponseType::Choose; resp.cardIds = {win ? low : high}; second = true; return true;
                }
                if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "quhu_victim") {
                    pickOption(resp, optionIndexContaining(req, "赵云")); victimChosen = true; return true;
                }
                return false;
            });
            const GameSnapshot snap = engine.snapshot();
            const std::vector<RenderEvent> events = engine.drainEvents();
            check(dr.ok && dr.stopped && used && first && second && targetListed && !secondTargetAsked, std::string("驱虎单步选目标确认直接进入拼点（无二次选择，") + (win ? "荀彧赢" : "荀彧没赢") + "）");
            if (win) {
                check(victimChosen && snap.players[2].hp == 3 && snap.players[0].hp == 3, "驱虎赢：张飞对其攻击范围内赵云造成1点伤害（4→3），荀彧不受伤");
            } else {
                check(!victimChosen && snap.players[0].hp == 2 && snap.players[2].hp == 4, "驱虎没赢：张飞对荀彧造成1点伤害（3→2）");
            }
            check(countEvent(events, RenderEventType::Pindian) == 1, "驱虎触发一次拼点事件");
        };
        runQuhu(true);
        runQuhu(false);
    }
    {
        Pool pool;
        const int filler = pool.take(CardType::Tao);
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("xunyu", Role::Lord, 3, {filler}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "节命场景可加载");
        bool playedSha = false, choseTarget = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !playedSha) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp); playedSha = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "jieming_target") {
                pickOption(resp, optionIndexContaining(req, "荀彧")); choseTarget = true; return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && playedSha && choseTarget, "节命在荀彧受伤后触发并选择补牌目标");
        check(snap.players[0].hp == 2 && snap.players[0].handCount == 3, "荀彧受伤（3→2）后节命将手牌补至 min(上限3,5)=3 张");
    }
    {
        Pool pool;
        const int redJudge = pool.take(CardType::Shan, Suit::Heart);
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = {pool.take(CardType::Shan), pool.take(CardType::Shan), redJudge, pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("wolong", Role::Lord, 3, {}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "八阵场景可加载");
        bool played = false, bazhenUsed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0});
                    if (!opt) return false;
                    applyOption(*opt, resp); played = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") {
                for (const ActionOption& m : req.methods) {
                    if (m.skillId == "bagua") {
                        resp.type = ResponseType::UseSkill; resp.skillId = "bagua"; bazhenUsed = true; return true;
                    }
                }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && played && bazhenUsed && snap.players[0].hp == 3, "八阵：无防具视为装备八卦阵，判定红色视为打出闪，张角...卧龙不受伤");
    }
    {
        Pool pool;
        const int redSha = pool.take(CardType::Sha, Suit::Heart);
        const int match = pool.take(CardType::Tao, Suit::Heart);
        const int shown = pool.take(CardType::Tao, Suit::Heart);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("wolong", Role::Lord, 3, {redSha, match}), makeSeat("zhangfei", Role::Rebel, 4, {shown})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "火计场景可加载");
        bool played = false, shownOk = false, discarded = false, showcaseOk = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::HuoGong, "huoji", redSha, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp); played = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "huogong_show") {
                resp.type = ResponseType::Choose; resp.cardIds = {shown}; shownOk = true; return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "huogong_discard") {
                showcaseOk = req.showcaseCards.size() == 1 && req.showcaseCards[0].id == shown && req.showcaseCards[0].type == CardType::Tao &&
                             engine.snapshot().activeShowcase.size() == 1 && engine.snapshot().activeShowcase[0].id == shown;
                resp.type = ResponseType::Choose; resp.cardIds = {match}; discarded = true; return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && shownOk && discarded, "火计：红色手牌当火攻使用并完成展示/弃同花色流程");
        check(showcaseOk && snap.activeShowcase.empty(), "火计转化火攻同样持续透传展示牌实体并在结算后清除");
        check(snap.players[1].hp == 3 && !containsId(snapshotHandIds(snap, 0), redSha) && !containsId(snapshotHandIds(snap, 0), match), "火计造成1点火焰伤害（4→3）并消耗两张手牌");
        bool useOk = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::UseCard && ev.skillId == "huoji" && ev.cardType == static_cast<int>(CardType::HuoGong)) useOk = true;
        check(useOk, "UseCard 记录火计转化火攻");
    }
    {
        Pool pool;
        const int black = pool.take(CardType::Sha, Suit::Spade);
        const int wz = pool.take(CardType::WuZhongShengYou);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("wolong", Role::Lord, 3, {black}), makeSeat("zhangfei", Role::Rebel, 4, {wz})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "看破场景可加载");
        bool played = false, countered = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayAction(req, CardType::WuZhongShengYou, "", wz); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskWuxie && req.player == 0) {
                resp.type = ResponseType::RespondCard; resp.cardIds = {black}; countered = true; return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && countered && snap.players[1].handCount == 2, "看破：黑色手牌当无懈可击抵消张飞无中生有，张飞仅剩摸牌阶段2张手牌");
        bool wuxieOk = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Wuxie && ev.skillId == "kanpo") wuxieOk = true;
        check(wuxieOk && !containsId(snapshotHandIds(snap, 0), black), "Wuxie 事件记录看破技能且黑色牌离开手牌");
    }
    {
        Pool pool;
        const int c1 = pool.take(CardType::Sha, Suit::Club);
        const int c2 = pool.take(CardType::Shan, Suit::Club);
        if (c2 < 0) {
            // fallback: find any club card as second
        }
        const int club2 = c2 >= 0 ? c2 : pool.takeIf([](const Card& c) { return c.suit == Suit::Club; });
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("pangtong", Role::Lord, 3, {c1, club2}), makeSeat("zhangfei", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "连环场景可加载");
        bool recastSent = false, used = false, listedOk = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!recastSent) {
                    listedOk = containsId(req.recastable, c1);
                    resp.type = ResponseType::Recast; resp.cardIds = {c1}; recastSent = true; return true;
                }
                if (!used) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::TieSuo, "lianhuan", club2, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp); used = true; return true;
                }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && recastSent && used && listedOk, "连环：梅花手牌可重铸也可当铁索连环使用");
        check(containsId(snapshotDiscardIds(snap), c1) && !containsId(snapshotHandIds(snap, 0), club2) && snap.players[1].chained, "重铸梅花牌置入弃牌堆，另一张梅花牌当铁索连环横置张飞");
        check(hasTextContaining(events, "重铸") && countEvent(events, RenderEventType::UseCard) >= 1, "连环重铸/使用事件正确");
    }
    {
        Pool pool;
        const int filler = pool.take(CardType::Shan);
        const int armor = pool.take(CardType::BaGuaZhen);
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("pangtong", Role::Lord, 1, {filler}, {armor}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "涅槃场景可加载");
        bool played = false, asked = false;
        int taoAsks = 0;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") { resp.type = ResponseType::Pass; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "niepan") { asked = true; pickOption(resp, 0); return true; }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "tao_self") { ++taoAsks; return false; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked && taoAsks == 0, "涅槃在濒死时优先询问，发动后不再进入求桃");
        check(snap.players[0].alive && snap.players[0].hp == 3 && snap.players[0].handCount == 3, "涅槃：弃置区域内所有牌后摸3张牌，体力回复至3");
        check(snap.players[0].equips.empty() && engine.isLimitedUsed(0, "niepan") && hasTextContaining(events, "涅槃"), "涅槃弃置装备、标记限定技已发动且记录事件");
    }
}


void testFireGenerals2() {
    section("9h. 火·太史慈天义 / 庞德猛进 / 袁绍乱击血裔 / 颜良文丑双雄");
    auto runTianyi = [](bool win) {
        Pool pool;
        const int high = pool.takeIf([](const Card& c) { return c.rank == 13; });
        const int low = pool.takeIf([](const Card& c) { return c.rank == 1; });
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("taishici", Role::Lord, 4, {win ? high : low, sha}), makeSeat("zhangfei", Role::Rebel, 4, {win ? low : high}),
                       makeSeat("zhaoyun", Role::Rebel, 4, {}), makeSeat("lvmeng", Role::Renegade, 4, {}), makeSeat("ganning", Role::Loyalist, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "天义场景可加载"); return; }
        bool used = false, first = false, second = false, targetListed = false, secondTargetAsked = false;
        bool farTargetAllowed = false, pairAllowed = false, anyShaAfterLose = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "tianyi");
                    if (!sk || sk->targetIds != std::vector<int>({1}) || sk->minTargets != 1 || sk->maxTargets != 1) return false;
                    targetListed = true;
                    resp.type = ResponseType::UseSkill; resp.skillId = "tianyi"; resp.targetIds = {1}; resp.cardIds = {};
                    used = true; return true;
                }
                for (const ActionOption& a : req.actions) {
                    if (a.cardType != static_cast<int>(CardType::Sha) || a.cardIds != std::vector<int>{sha}) continue;
                    if (!win) anyShaAfterLose = true;
                    if (a.targetIds == std::vector<int>{2}) farTargetAllowed = true;
                    bool has1 = false, has2 = false;
                    for (int t : a.targetIds) { if (t == 1) has1 = true; if (t == 2) has2 = true; }
                    if (has1 && has2) pairAllowed = true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "tianyi_target") { secondTargetAsked = true; return false; }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "pindian_initiator") { resp.type = ResponseType::Choose; resp.cardIds = {win ? high : low}; first = true; return true; }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "pindian_target") { resp.type = ResponseType::Choose; resp.cardIds = {win ? low : high}; second = true; return true; }
            return false;
        });
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && used && first && second && targetListed && !secondTargetAsked, std::string("天义单步选目标确认直接进入拼点（无二次选择，") + (win ? "赢" : "没赢") + "）");
        check(countEvent(events, RenderEventType::Pindian) == 1, "天义触发拼点事件");
        if (win) {
            check(farTargetAllowed && pairAllowed, "天义赢：出杀无距离限制（可指定距离2的seat2），并可多指定一个目标（seat1+seat2组合）");
        } else {
            check(!anyShaAfterLose, "天义没赢：本回合出牌列表不再提供任何【杀】选项");
        }
    };
    runTianyi(true);
    runTianyi(false);

    {
        Pool pool;
        const int horse = pool.take(CardType::ChiTu);
        const int redSha = pool.take(CardType::Sha, Suit::Diamond);
        const int shan = pool.take(CardType::Shan);
        const int targetHorse = pool.take(CardType::DiLu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        {
            ScenarioSetup setup;
            setup.seats = {makeSeat("pangde", Role::Lord, 4, {}), makeSeat("zhangfei", Role::Rebel, 4, {}),
                           makeSeat("zhaoyun", Role::Renegade, 4, {}), makeSeat("lvmeng", Role::Loyalist, 4, {})};
            setup.deck = deck;
            Engine engine(GameConfig{});
            check(engine.beginScenario(setup), "马术场景可加载");
            checkInt("马术：庞德计算与其他角色的距离-1（seat0→seat2 3人路径基础2变1）", engine.distance(0, 2), 1);
        }
        ScenarioSetup setup;
        setup.seats = {makeSeat("pangde", Role::Lord, 4, {redSha}), makeSeat("zhangfei", Role::Rebel, 4, {shan}, {targetHorse})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "猛进场景可加载");
        bool played = false, gaveShan = false, asked = false, discarded = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", redSha, {1}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") { resp.type = ResponseType::RespondCard; resp.cardIds = {shan}; gaveShan = true; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "mengjin") {
                const int yesIdx = optionIndexContaining(req, "发动");
                if (yesIdx >= 0) { pickOption(resp, yesIdx); asked = true; return true; }
                pickOption(resp, optionIndexByCard(req, targetHorse)); discarded = true; return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && gaveShan && asked && discarded, "猛进：杀被闪抵消后询问发动并弃置张飞装备区坐骑");
        check(snap.players[1].hp == 4 && snap.players[1].equips.empty() && containsId(snapshotDiscardIds(snap), redSha), "张飞打出闪抵消杀，坐骑被猛进弃置，体力不变且杀进入弃牌堆");
        check(hasTextContaining(events, "猛进"), "战报记录猛进");
        (void)horse;
    }
    {
        Pool pool;
        const int a = pool.take(CardType::Sha, Suit::Spade);
        const int b = pool.take(CardType::Sha, Suit::Spade);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("yuanshao", Role::Lord, 4, {a, b}), makeSeat("zhangfei", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "乱击场景可加载");
        bool used = false, picked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) { const ActionOption* sk = findSkillOption(req, "luanji"); if (!sk) return false; applyOption(*sk, resp); used = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "luanji_cards") { resp.type = ResponseType::Choose; resp.cardIds = {a, b}; picked = true; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && used && picked, "乱击：选择两张同花色手牌当万箭齐发使用");
        check(snap.players[1].hp == 3 && snap.players[2].hp == 3 && !containsId(snapshotHandIds(snap, 0), a) && !containsId(snapshotHandIds(snap, 0), b), "万箭齐发对两名其他角色各造成1点伤害，两张手牌消耗");
        bool useOk = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::UseCard && ev.skillId == "luanji" && ev.cardType == static_cast<int>(CardType::WanJianQiFa)) useOk = true;
        check(useOk, "UseCard 记录乱击转化万箭齐发");
    }
    {
        Pool pool(DeckMode::Military);
        const std::vector<int> hand = pool.takeMany(CardType::Shan, 7);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 6);
        ScenarioSetup setup;
        setup.seats = {makeSeat("yuanshao", Role::Lord, 4, hand), makeSeat("lvbu", Role::Rebel, 4, {}), makeSeat("huatuo", Role::Loyalist, 3, {}),
                       makeSeat("zhangliao", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "血裔场景可加载");
        bool ended = false;
        int discardNeed = -1;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) { if (!ended) { ended = true; resp.type = ResponseType::EndPlay; return true; } return false; }
            if (req.kind == RequestKind::Discard && req.player == 0) {
                discardNeed = req.minCards;
                resp.type = ResponseType::Discard; resp.cardIds = {req.cards.front()}; return true;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        check(dr.ok && dr.stopped && ended, "血裔场景：出牌阶段结束进入弃牌阶段");
        checkInt("血裔：主公袁绍体力4 + 其他2名群雄×2 = 手牌上限8；9张手牌只须弃1张", discardNeed, 1);
    }
    {
        Pool pool;
        const int blackSha = pool.take(CardType::Sha, Suit::Spade);
        const int redTao = pool.take(CardType::Tao, Suit::Heart);
        const int judgeCard = pool.take(CardType::Shan, Suit::Heart);
        const std::vector<int> deck = {judgeCard, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan),
                                       pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("yanliangwenchou", Role::Lord, 4, {blackSha, redTao}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "双雄场景可加载");
        bool asked = false, duelBlack = false, duelRed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                for (const ActionOption& a : req.actions) {
                    if (a.skillId != "shuangxiong" || a.cardType != static_cast<int>(CardType::JueDou)) continue;
                    if (a.cardIds == std::vector<int>{blackSha}) duelBlack = true;
                    if (a.cardIds == std::vector<int>{redTao}) duelRed = true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "shuangxiong") {
                asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && asked, "双雄：摸牌阶段询问放弃摸牌改为判定");
        check(containsId(snapshotHandIds(snap, 0), judgeCard) && containsId(snapshotHandIds(snap, 0), redTao) && snap.players[0].handCount == 3, "双雄获得红桃判定牌，保留原手牌且未执行默认摸牌（共3张）");
        check(duelBlack && !duelRed, "双雄：红色判定牌使黑色手牌可当决斗使用，红色手牌不可转化");
    }
}


void testForestGenerals1() {
    section("9i. 林·徐晃断粮 / 曹丕行殇放逐颂威 / 孟获祸首再起 / 祝融巨象烈刃");
    {
        Pool pool;
        const int blackBasic = pool.take(CardType::Sha, Suit::Spade);
        const int blackTrick = pool.take(CardType::GuoHeChaiQiao, Suit::Spade);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("xuhuang", Role::Lord, 4, {blackBasic, blackTrick}), makeSeat("zhangfei", Role::Rebel, 4, {}),
                       makeSeat("zhaoyun", Role::Renegade, 4, {}), makeSeat("lvmeng", Role::Loyalist, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "断粮场景可加载");
        bool duelOk = false, trickBlocked = true, played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) {
                    for (const ActionOption& a : req.actions) {
                        if (a.skillId == "duanliang" && a.cardType == static_cast<int>(CardType::BingLiang) && a.cardIds == std::vector<int>{blackTrick}) trickBlocked = false;
                    }
                    const ActionOption* opt = findPlayActionTargets(req, CardType::BingLiang, "duanliang", blackBasic, {2});
                    if (!opt) return false;
                    duelOk = true; applyOption(*opt, resp); played = true; return true;
                }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && played && duelOk && trickBlocked, "断粮：黑色基本牌可当兵粮寸断对距离2角色使用，黑色锦囊不可转化");
        check(containsId(snapshotJudgeIds(snap, 2), blackBasic), "断粮转化的兵粮寸断置入距离2赵云判定区");
    }
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int ward = pool.take(CardType::GuoHeChaiQiao);
        const int horse = pool.take(CardType::ChiTu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("caopi", Role::Lord, 3, {sha}), makeSeat("zhangfei", Role::Rebel, 1, {ward}, {horse}),
                       makeSeat("lvmeng", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "行殇场景可加载");
        bool played = false, asked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "xingshang") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked && !snap.players[1].alive, "行殇：张飞阵亡时曹丕被询问并发动行殇");
        check(containsId(snapshotHandIds(snap, 0), ward) && containsId(snapshotHandIds(snap, 0), horse) && snap.players[1].handCount == 0 && snapshotEquipIds(snap, 1).empty(), "曹丕获得阵亡张飞的手牌与装备");
        check(countEvent(events, RenderEventType::Skill) > 0, "战报记录行殇技能事件");
    }
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("caopi", Role::Lord, 3, {}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "放逐场景可加载");
        bool played = false, asked = false, targetChosen = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "fangzhu") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "fangzhu_target") { targetChosen = true; pickOption(resp, 0); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && played && asked && targetChosen, "放逐在受伤后询问并选择其他角色");
        check(snap.players[0].hp == 2 && snap.players[1].turnedOver && snap.players[1].handCount == 3, "曹丕受伤（3→2），张飞摸已损失体力1张牌并翻面（手牌3、turnedOver）");
    }
    {
        Pool pool;
        const int lebu = pool.take(CardType::LeBuSiShu);
        const int blackJudge = pool.take(CardType::Sha, Suit::Spade);
        const std::vector<int> deck = {blackJudge, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan),
                                       pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        const int songweiCard = deck[1];
        ScenarioSetup setup;
        setup.seats = {makeSeat("caopi", Role::Lord, 3, {}), makeSeat("xiahoudun", Role::Rebel, 4, {}, {}, {lebu})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "颂威场景可加载");
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse&) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && snap.currentPlayer == 0, "颂威场景结算至曹丕回合");
        check(containsId(snapshotHandIds(snap, 0), songweiCard), "其他魏势力夏侯惇黑色判定生效后，主公曹丕摸一张牌（获得牌堆第2张）");
        check(countEvent(events, RenderEventType::Skill) > 0, "战报记录颂威技能事件");
    }
    {
        Pool pool;
        const int nanman = pool.take(CardType::NanManRuQin);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunquan", Role::Lord, 4, {nanman}), makeSeat("menghuo", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "祸首场景可加载");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && snap.players[1].hp == 4 && snap.players[2].hp == 3, "祸首：孟获免疫南蛮入侵，赵云受到1点伤害");
        bool sourceOk = false;
        for (const RenderEvent& ev : events) if (ev.type == RenderEventType::Damage && ev.target == 2 && ev.player == 1 && ev.value == 1) sourceOk = true;
        check(sourceOk && hasTextContaining(events, "祸首"), "南蛮入侵对赵云的伤害来源改为孟获，并记录祸首无效事件");
    }
    {
        Pool pool;
        const int heartCard = pool.take(CardType::Tao, Suit::Heart);
        const int blackCard = pool.take(CardType::Sha, Suit::Spade);
        const std::vector<int> deck = {heartCard, blackCard, pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("menghuo", Role::Lord, 2, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "再起场景可加载");
        bool asked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "zaiqi") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && asked, "再起：摸牌阶段询问放弃摸牌并亮牌");
        check(snap.players[0].hp == 3 && containsId(snapshotHandIds(snap, 0), blackCard) && !containsId(snapshotHandIds(snap, 0), heartCard), "再起亮出2张：红桃桃子回复1点体力，黑桃闪获得手牌");
        check(containsId(snapshotDiscardIds(snap), heartCard) && hasTextContaining(events, "再起"), "红桃牌置入弃牌堆并记录再起事件");
    }
    {
        Pool pool;
        const int nanman = pool.take(CardType::NanManRuQin);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunquan", Role::Lord, 4, {nanman}), makeSeat("zhurong", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "巨象场景可加载");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayAction(req, CardType::NanManRuQin, "", nanman); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && snap.players[1].hp == 4 && snap.players[2].hp == 3, "巨象：祝融免疫南蛮入侵，赵云受到1点伤害");
        check(containsId(snapshotHandIds(snap, 1), nanman) && hasTextContaining(events, "巨象"), "南蛮入侵结算完毕置入弃牌堆后由祝融获得");
    }
    {
        Pool pool;
        const int high = pool.takeIf([](const Card& c) { return c.rank == 13; });
        const int low = pool.takeIf([](const Card& c) { return c.rank == 1; });
        const int sha = pool.take(CardType::Sha);
        const int extra = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhurong", Role::Lord, 4, {sha, high}), makeSeat("zhangfei", Role::Rebel, 4, {low, extra})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "烈刃场景可加载");
        bool played = false, asked = false, first = false, second = false, picked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "lieren") {
                if (optionIndexContaining(req, "发动") >= 0) { asked = true; pickOption(resp, 0); return true; }
                picked = true; pickOption(resp, 0); return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "pindian_initiator") { resp.type = ResponseType::Choose; resp.cardIds = {high}; first = true; return true; }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "pindian_target") { resp.type = ResponseType::Choose; resp.cardIds = {low}; second = true; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked && first && second && picked, "烈刃在杀造成伤害后发动拼点并选择获得目标一张牌");
        check(snap.players[1].hp == 3 && containsId(snapshotHandIds(snap, 0), extra) && snapshotHandIds(snap, 1).empty(), "烈刃拼点赢：祝融获得张飞剩余手牌，张飞空手");
        check(countEvent(events, RenderEventType::Pindian) == 1, "烈刃触发拼点事件");
    }
}


void testForestGenerals2() {
    section("9j. 林·孙坚英魂 / 鲁肃好施缔盟 / 董卓酒池肉林崩坏暴虐 / 贾诩完杀帷幕");
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunjian", Role::Lord, 2, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "英魂场景可加载");
        bool targetChosen = false, modeChosen = false, discarded = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "yinghun_target") { targetChosen = true; pickOption(resp, 0); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "yinghun_mode") { modeChosen = true; pickOption(resp, optionIndexContaining(req, "摸2张牌")); return true; }
            if (req.kind == RequestKind::Discard && req.player == 1 && req.purpose == "yinghun_discard") { discarded = true; resp.type = ResponseType::Discard; resp.cardIds = {req.cards.front()}; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && targetChosen && modeChosen && discarded, "英魂（已损失2体力）选择目标并执行摸2弃1");
        check(snap.players[1].handCount == 1 && countEvent(events, RenderEventType::Skill) > 0, "张飞摸2张牌后弃置1张，剩余手牌1张，记录英魂");
    }
    {
        Pool pool;
        const std::vector<int> hand = pool.takeMany(CardType::Shan, 3);
        const int zhaoCard = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("lusu", Role::Lord, 3, hand), makeSeat("zhangfei", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Renegade, 4, {zhaoCard})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "好施场景可加载");
        bool asked = false, gave = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "haoshi") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "haoshi_give") {
                gave = true; resp.type = ResponseType::Choose;
                for (int i = 0; i < req.minCards && i < static_cast<int>(req.cards.size()); ++i) resp.cardIds.push_back(req.cards[static_cast<std::size_t>(i)]);
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && asked && gave, "好施：摸牌阶段额外摸2张并交出半数手牌");
        check(snap.players[0].handCount == 4 && snap.players[1].handCount == 3 && snap.players[2].handCount == 1, "鲁肃3+摸4=7张，给最少手牌的张飞3张，自己剩4张，seat2仍1张");
    }
    {
        Pool pool;
        const int zhangCard = pool.take(CardType::Tao);
        const int b = pool.take(CardType::Sha);
        const int c = pool.take(CardType::GuoHeChaiQiao);
        const int d = pool.take(CardType::WuZhongShengYou);
        const std::vector<int> zhaoHand = {b, c, d};
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("lusu", Role::Lord, 3, {pool.take(CardType::Shan), pool.take(CardType::Shan)}),
                       makeSeat("zhangfei", Role::Rebel, 4, {zhangCard}), makeSeat("zhaoyun", Role::Renegade, 4, zhaoHand)};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "缔盟场景可加载");
        bool used = false, first = false, second = false, costPaid = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "haoshi") { pickOption(resp, optionIndexContaining(req, "取消")); return true; }
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "dimeng");
                    if (!sk) return false;
                    applyOption(*sk, resp); used = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "dimeng_first") { first = true; pickOption(resp, optionIndexContaining(req, "张飞")); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "dimeng_second") { second = true; pickOption(resp, optionIndexContaining(req, "赵云")); return true; }
            if (req.kind == RequestKind::Discard && req.player == 0 && req.purpose == "dimeng_cost") {
                costPaid = true; resp.type = ResponseType::Discard;
                for (int i = 0; i < req.minCards && i < static_cast<int>(req.cards.size()); ++i) resp.cardIds.push_back(req.cards[static_cast<std::size_t>(i)]);
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && first && second && costPaid, "缔盟：选择两名其他角色并弃置手牌数差值张数");
        check(sameIdSet(snapshotHandIds(snap, 1), zhaoHand) && sameIdSet(snapshotHandIds(snap, 2), {zhangCard}), "张飞与赵云手牌互换（3张↔1张）");
        checkInt("鲁肃原手牌2+摸牌2=4，支付差值2张后剩2张", snap.players[0].handCount, 2);
    }
    {
        Pool pool(DeckMode::Military);
        const int spadeCard = pool.take(CardType::GuoHeChaiQiao, Suit::Spade);
        const int sha = pool.take(CardType::Sha);
        const int shan1 = pool.take(CardType::Shan);
        const int shan2 = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("dongzhuo", Role::Lord, 8, {spadeCard, sha}), makeSeat("xiaoqiao", Role::Rebel, 3, {shan1, shan2})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "酒池肉林场景可加载");
        int phase = 0;
        int shanAsks = 0;
        bool jiuUsed = false, shaUsed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (phase == 0) {
                    const ActionOption* opt = findPlayAction(req, CardType::Jiu, "jiuchi", spadeCard);
                    if (!opt) return false;
                    applyOption(*opt, resp); jiuUsed = true; phase = 1; return true;
                }
                if (phase == 1) {
                    const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {1});
                    if (!opt) return false;
                    applyOption(*opt, resp); shaUsed = true; phase = 2; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 1 && req.purpose == "sha_shan") {
                ++shanAsks; resp.type = ResponseType::RespondCard;
                resp.cardIds = {req.cards.empty() ? -1 : req.cards.front()};
                return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && jiuUsed && shaUsed && shanAsks == 2, "酒池：黑桃手牌当酒使用后出杀，对小乔【肉林】需依次打出两张闪");
        check(snap.players[1].hp == 3 && !snap.players[0].drunk && snapshotHandIds(snap, 1).empty(), "小乔打出两张闪抵消杀且体力不变，董卓酒标记已消耗");
        check(snap.players[0].handCount >= 0 && !containsId(snapshotHandIds(snap, 0), spadeCard) && !containsId(snapshotHandIds(snap, 0), sha), "酒池黑桃牌与杀均已离开董卓手牌");
    }
    auto runBenghuai = [](bool lowerMax) {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 12);
        ScenarioSetup setup;
        setup.seats = {makeSeat("dongzhuo", Role::Lord, 8, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "崩坏场景可加载"); return; }
        bool asked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) { resp.type = ResponseType::EndPlay; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "benghuai_choice") { asked = true; pickOption(resp, lowerMax ? 1 : 0); return true; }
            if (req.kind == RequestKind::PlayAction) return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && asked, std::string("崩坏在结束阶段触发（") + (lowerMax ? "减体力上限" : "失去体力") + "）");
        if (!lowerMax) check(snap.players[0].hp == 7 && snap.players[0].maxHp == 8, "崩坏选择失去1点体力：董卓 8→7，上限保持8");
        else check(snap.players[0].maxHp == 7 && snap.players[0].hp == 7, "崩坏选择减1点体力上限：上限8→7且体力同步压至7");
    };
    runBenghuai(false);
    runBenghuai(true);
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int spadeJudge = pool.take(CardType::Sha, Suit::Spade);
        const std::vector<int> deck = {pool.take(CardType::Shan), pool.take(CardType::Shan), spadeJudge,
                                       pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("dongzhuo", Role::Lord, 5, {}), makeSeat("lvbu", Role::Rebel, 4, {sha}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "暴虐场景可加载");
        bool played = false, asked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {2}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "baonue") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked, "暴虐：其他群雄吕布造成伤害后董卓被询问发动");
        check(snap.players[2].hp == 3 && snap.players[0].hp == 6 && hasTextContaining(events, "暴虐"), "吕布对赵云造成1点伤害，暴虐判定黑桃令主公董卓回复1点体力（5→6）");
    }
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int tao = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("guojia", Role::Lord, 1, {}), makeSeat("jiaxu", Role::Rebel, 3, {sha}), makeSeat("huatuo", Role::Loyalist, 3, {tao})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "完杀场景可加载");
        bool played = false, alliedTaoAsked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 2) { alliedTaoAsked = true; return false; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && played && !alliedTaoAsked && !snap.players[0].alive, "完杀：贾诩回合内郭嘉濒死，华佗持有桃却不能被询问救援，主公阵亡");
        check(snap.players[2].handCount >= 1 && containsId(snapshotHandIds(snap, 2), tao), "华佗的桃未被使用");
    }
    {
        Pool pool;
        const int black = pool.take(CardType::GuoHeChaiQiao, Suit::Spade);
        const int red = pool.take(CardType::JueDou, Suit::Diamond);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunquan", Role::Lord, 4, {black, red}), makeSeat("jiaxu", Role::Rebel, 3, {pool.take(CardType::Shan)}), makeSeat("zhangfei", Role::Renegade, 4, {pool.take(CardType::Shan)})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "帷幕场景可加载");
        bool noBlackTarget = true, hasRedTarget = false, sawBlack = false, sawRed = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse&) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                for (const ActionOption& a : req.actions) {
                    if (a.cardType == static_cast<int>(CardType::GuoHeChaiQiao) && a.cardIds == std::vector<int>{black}) {
                        sawBlack = true;
                        for (int t : a.targetIds) if (t == 1) noBlackTarget = false;
                    }
                    if (a.cardType == static_cast<int>(CardType::JueDou) && a.cardIds == std::vector<int>{red}) {
                        sawRed = true;
                        for (int t : a.targetIds) if (t == 1) hasRedTarget = true;
                    }
                }
                return false;
            }
            return false;
        });
        (void)dr;
        check(sawBlack && noBlackTarget, "帷幕：黑色过河拆桥的合法目标不包含贾诩");
        check(sawRed && hasRedTarget, "帷幕：红色决斗仍可指定贾诩为目标");
    }
}


void testMountainGenerals1() {
    section("9k. 山·张郃巧变 / 邓艾屯田凿险急袭 / 姜维挑衅志继 / 刘禅享乐放权若愚");
    {
        Pool pool;
        const int cost = pool.take(CardType::Shan);
        const int cardX = pool.take(CardType::Tao);
        const int cardY = pool.take(CardType::WuZhongShengYou);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhanghe", Role::Lord, 4, {cost}), makeSeat("zhangfei", Role::Rebel, 4, {cardX}), makeSeat("zhaoyun", Role::Renegade, 4, {cardY})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "巧变摸牌场景可加载");
        bool asked = false, costOk = false, targetOk = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiaobian_ask") {
                if (req.prompt.find("摸牌阶段") != std::string::npos) { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); }
                else pickOption(resp, optionIndexContaining(req, "取消"));
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "qiaobian_cost") { costOk = true; resp.type = ResponseType::Choose; resp.cardIds = {cost}; return true; }
            if (req.kind == RequestKind::ChooseTarget && req.player == 0 && req.purpose == "qiaobian_draw") { targetOk = true; resp.type = ResponseType::Choose; resp.targetIds = {1, 2}; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && asked && costOk && targetOk, "巧变：弃1张手牌跳过摸牌阶段，并选择至多两名角色");
        check(sameIdSet(snapshotHandIds(snap, 0), {cardX, cardY}) && snapshotHandIds(snap, 1).empty() && snapshotHandIds(snap, 2).empty(), "张郃跳过摸牌，各获得张飞/赵云一张手牌");
        check(hasTextContaining(events, "巧变"), "事件记录巧变跳过摸牌");
    }
    auto runQiaobianMove = [](bool moveJudge) {
        Pool pool;
        const int cost = pool.take(CardType::Shan);
        const int lebu = pool.take(CardType::LeBuSiShu);
        const int horse = pool.take(CardType::ChiTu);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhanghe", Role::Lord, 4, {cost}), makeSeat("zhangfei", Role::Rebel, 4, {}, {horse}, {lebu}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        if (!engine.beginScenario(setup)) { check(false, "巧变移动场景可加载"); return; }
        bool asked = false, costOk = false, cardOk = false, targetOk = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiaobian_ask") {
                if (req.prompt.find("出牌阶段") != std::string::npos) { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); }
                else pickOption(resp, optionIndexContaining(req, "取消"));
                return true;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "qiaobian_cost") { costOk = true; resp.type = ResponseType::Choose; resp.cardIds = {cost}; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiaobian_card") {
                cardOk = true; pickOption(resp, optionIndexContaining(req, moveJudge ? "乐不思蜀" : "赤兔")); return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "qiaobian_target") { targetOk = true; pickOption(resp, optionIndexContaining(req, "赵云")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && asked && costOk && cardOk && targetOk, std::string("巧变：弃牌跳过出牌阶段并移动") + (moveJudge ? "判定牌" : "装备牌"));
        if (moveJudge) {
            check(containsId(snapshotJudgeIds(snap, 2), lebu) && snapshotJudgeIds(snap, 1).empty() && containsId(snapshotEquipIds(snap, 1), horse), "乐不思蜀从张飞判定区移动到赵云判定区，张飞装备保留");
        } else {
            check(containsId(snapshotEquipIds(snap, 2), horse) && snapshotEquipIds(snap, 1).empty() && containsId(snapshotDiscardIds(snap), lebu), "赤兔从张飞装备区移动到赵云装备区，张飞判定区乐不思蜀随后正常判定进入弃牌堆");
        }
        check(hasTextContaining(events, "巧变"), "事件记录巧变移动牌");
    };
    runQiaobianMove(true);
    runQiaobianMove(false);
    {
        Pool pool;
        const int g1 = pool.take(CardType::GuoHeChaiQiao);
        const int g2 = pool.take(CardType::GuoHeChaiQiao);
        const int g3 = pool.take(CardType::GuoHeChaiQiao);
        const int h1 = pool.take(CardType::Shan);
        const int h2 = pool.take(CardType::Shan);
        const int h3 = pool.take(CardType::Shan);
        std::vector<int> deck;
        for (int i = 0; i < 9; ++i) deck.push_back(pool.takeIf([](const Card& c) { return isBlack(c.suit); }));
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangfei", Role::Lord, 4, {g1, g2, g3}), makeSeat("dengai", Role::Rebel, 4, {h1, h2, h3}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "屯田场景可加载");
        int guohePhase = 0, tuntianYes = 0;
        bool usedJixi = false, jixiListed = false, jixiTarget = false, jixiPicked = false;
        int maxHpAtTurn = -1, tianAtTurn = -1;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "tuntian") { ++tuntianYes; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guohe") { pickOption(resp, optionIndexContaining(req, "手牌")); return true; }
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (guohePhase == 0) { const ActionOption* o = findPlayActionTargets(req, CardType::GuoHeChaiQiao, "", g1, {1}); if (!o) return false; applyOption(*o, resp); ++guohePhase; return true; }
                if (guohePhase == 1) { const ActionOption* o = findPlayActionTargets(req, CardType::GuoHeChaiQiao, "", g2, {1}); if (!o) return false; applyOption(*o, resp); ++guohePhase; return true; }
                if (guohePhase == 2) { const ActionOption* o = findPlayActionTargets(req, CardType::GuoHeChaiQiao, "", g3, {1}); if (!o) return false; applyOption(*o, resp); ++guohePhase; return true; }
                if (guohePhase == 3) { resp.type = ResponseType::EndPlay; ++guohePhase; return true; }
                return false;
            }
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!usedJixi) {
                    jixiListed = findSkillOption(req, "jixi") != nullptr;
                    maxHpAtTurn = engine.player(1).maxHp;
                    tianAtTurn = engine.pileCount(1, "田");
                    const ActionOption* sk = findSkillOption(req, "jixi");
                    if (!sk) return false;
                    applyOption(*sk, resp); usedJixi = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "jixi_target") { jixiTarget = true; pickOption(resp, optionIndexContaining(req, "张飞")); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "jixi_card") { jixiPicked = true; pickOption(resp, 0); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "shunshou") { pickOption(resp, optionIndexContaining(req, "手牌")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && tuntianYes == 3, "屯田：回合外三次失去牌各触发一次判定，成功获得3张田");
        check(jixiListed && maxHpAtTurn == 3 && tianAtTurn == 3, "凿险觉醒：准备阶段田>=3自动减1体力上限并获得急袭（上限4→3，田3）");
        check(usedJixi && jixiTarget && jixiPicked && snap.players[1].handCount > 0 && engine.pileCount(1, "田") == 2, "急袭：将一张田当顺手牵羊对张飞使用并摸/获得其一张牌，田剩2");
        check(countEvent(events, RenderEventType::Skill) >= 3, "事件记录屯田、凿险与急袭技能事件");
    }
    {
        Pool pool;
        const int filler = pool.take(CardType::Tao);
        const int shan1 = pool.take(CardType::Shan);
        const int shan2 = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("jiangwei", Role::Lord, 4, {filler}), makeSeat("zhangfei", Role::Rebel, 4, {shan1, shan2})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "挑衅场景可加载");
        bool used = false, targetChosen = false, picked = false, targetListed = false, secondTargetAsked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "tiaoxin");
                    if (!sk || sk->targetIds != std::vector<int>({1}) || sk->minTargets != 1 || sk->maxTargets != 1) return false;
                    targetListed = true;
                    resp.type = ResponseType::UseSkill; resp.skillId = "tiaoxin"; resp.targetIds = {1}; resp.cardIds = {};
                    used = true; targetChosen = true; return true;
                }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "tiaoxin_target") { secondTargetAsked = true; return false; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "tiaoxin") { picked = true; pickOption(resp, optionIndexContaining(req, "手牌")); return true; }
            if (req.kind == RequestKind::AskCard && req.player == 1) { resp.type = ResponseType::Pass; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && targetChosen && picked && targetListed && !secondTargetAsked, "挑衅：预置合法目标，UseSkill 单步带目标提交后令目标选择是否出杀，未出杀则弃牌");
        check(snap.players[1].handCount == 1 && snap.players[0].hp == 4, "张飞未出杀被弃置1张手牌（2→1），姜维体力不变");
    }
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("jiangwei", Role::Lord, 4, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "志继场景可加载");
        bool chose = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "zhiji_choice") { chose = true; pickOption(resp, optionIndexContaining(req, "摸两张牌")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && chose, "志继：准备阶段无手牌时觉醒并选择摸两张牌");
        check(snap.players[0].maxHp == 3 && snap.players[0].hp == 3 && snap.players[0].handCount == 4 && engine.hasSkill(0, "guanxing"), "志继：摸2后正常摸牌阶段共4手牌，减1体力上限(4→3)并获得观星");
        check(engine.isLimitedUsed(0, "zhiji") && countEvent(events, RenderEventType::Skill) > 0, "志继觉醒标记及事件记录正确");
    }
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("liushan", Role::Lord, 3, {}), makeSeat("zhangfei", Role::Rebel, 4, {sha, filler})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "享乐场景可加载");
        bool played = false, asked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "xiangle_discard") { asked = true; resp.type = ResponseType::Pass; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked && snap.players[0].hp == 3, "享乐：成为杀目标时询问使用者弃基本牌，使用者放弃则杀对刘禅无效");
        check(containsId(snapshotDiscardIds(snap), sha) && hasTextContaining(events, "享乐"), "杀置入弃牌堆且记录享乐");
    }
    {
        Pool pool;
        const int filler = pool.take(CardType::Shan);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("liushan", Role::Lord, 3, {filler}), makeSeat("zhangfei", Role::Rebel, 4, {}), makeSeat("zhaoyun", Role::Loyalist, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "放权场景可加载");
        bool used = false, endAsked = false, costPaid = false, targetChosen = false;
        int firstOther = -1;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) { const ActionOption* sk = findSkillOption(req, "fangquan"); if (!sk) return false; applyOption(*sk, resp); used = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) { if (firstOther < 0) firstOther = req.player; return false; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "fangquan_end") { endAsked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::Discard && req.player == 0 && req.purpose == "fangquan_cost") { costPaid = true; resp.type = ResponseType::Discard; resp.cardIds = {req.cards.front()}; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "fangquan_target") { targetChosen = true; pickOption(resp, optionIndexContaining(req, "赵云")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && used && endAsked && costPaid && targetChosen, "放权：跳过出牌阶段，回合结束弃1手牌并选择赵云获得额外回合");
        check(firstOther == 2 && snap.currentPlayer == 2 && snap.turnNumber == 2, "额外回合立即由赵云（seat2）执行，早于正常下家张飞（seat1）");
        check(snap.players[0].handCount == 2 && hasTextContaining(events, "放权"), "刘禅消耗1张手牌（3→2）并记录放权事件");
    }
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("liushan", Role::Lord, 2, {}), makeSeat("zhangfei", Role::Rebel, 3, {}), makeSeat("zhaoyun", Role::Loyalist, 3, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "若愚场景可加载");
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse&) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.stopped, "若愚：准备阶段自动觉醒后进入刘禅出牌阶段");
        check(snap.players[0].maxHp == 4 && snap.players[0].hp == 3 && engine.hasSkill(0, "jijiang") && engine.isLimitedUsed(0, "ruoyu"), "若愚：体力全场最少触发，加1体力上限(3→4)、回1体力(2→3)并获得激将");
    }
}


void testMountainGenerals2() {
    section("9l. 山·孙策激昂魂姿制霸 / 张昭张纮直谏固政 / 左慈化身新生 / 蔡文姬悲歌断肠");
    {
        Pool pool;
        const int redSha = pool.take(CardType::Sha, Suit::Heart);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunce", Role::Lord, 4, {redSha}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "激昂场景可加载");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", redSha, {1}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && snap.players[1].hp == 3 && snap.players[0].handCount == 3, "激昂：孙策使用红色【杀】指定目标后摸1张牌（手牌2→3），张飞受1点伤害");
        check(containsId(snapshotHandIds(snap, 0), deck[2]) && countEvent(events, RenderEventType::Skill) > 0, "激昂摸到牌堆顶下一张牌并产生技能事件");
    }
    {
        Pool pool;
        const int redSha = pool.take(CardType::Sha, Suit::Heart);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunce", Role::Lord, 4, {}), makeSeat("zhangfei", Role::Rebel, 4, {redSha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "激昂成为目标场景可加载");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", redSha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") { resp.type = ResponseType::Pass; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && played && snap.players[0].handCount == 1 && snap.players[0].hp == 3, "激昂：孙策成为红色【杀】目标后摸1张牌（手牌0→1），受到1点伤害");
    }
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunce", Role::Lord, 1, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "魂姿场景可加载");
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption) return false;
            (void)resp;
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped, "魂姿自动觉醒后进入孙策出牌阶段");
        check(snap.players[0].maxHp == 3 && engine.hasSkill(0, "yingzi") && engine.hasSkill(0, "yinghun") && engine.isLimitedUsed(0, "hunzi"), "魂姿：体力为1时觉醒，减1体力上限(4→3)并获得英姿与英魂");
        checkInt("魂姿获得英姿后摸牌阶段摸3张手牌", snap.players[0].handCount, 3);
    }
    {
        Pool pool;
        const int low = pool.takeIf([](const Card& c) { return c.rank == 1; });
        const int high = pool.takeIf([](const Card& c) { return c.rank == 13; });
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("sunce", Role::Lord, 4, {high}), makeSeat("ganning", Role::Rebel, 4, {low}), makeSeat("zhaoyun", Role::Renegade, 4, {})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "制霸场景可加载");
        bool used = false, first = false, second = false, gainAsked = false, noAgain = false, targetListed = false, secondTargetAsked = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!used) {
                    const ActionOption* sk = findSkillOption(req, "zhiba");
                    if (!sk || sk->targetIds != std::vector<int>({0}) || sk->minTargets != 1 || sk->maxTargets != 1) return false;
                    targetListed = true;
                    resp.type = ResponseType::UseSkill; resp.skillId = "zhiba"; resp.targetIds = {0}; resp.cardIds = {};
                    used = true; return true;
                }
                noAgain = findSkillOption(req, "zhiba") == nullptr;
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 1 && req.purpose == "zhiba_target") { secondTargetAsked = true; return false; }
            if (req.kind == RequestKind::ChooseCards && req.player == 1 && req.purpose == "pindian_initiator") { resp.type = ResponseType::Choose; resp.cardIds = {low}; first = true; return true; }
            if (req.kind == RequestKind::ChooseCards && req.player == 0 && req.purpose == "pindian_target") { resp.type = ResponseType::Choose; resp.cardIds = {high}; second = true; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "zhiba_gain") { gainAsked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && first && second && gainAsked && noAgain && targetListed && !secondTargetAsked, "制霸：单步带主公目标提交直接进入拼点，无二次选择；没赢后主公选择获得两张拼点牌，同阶段限一次");
        check(sameIdSet(snapshotHandIds(snap, 0), {low, high}) && !containsId(snapshotHandIds(snap, 1), low), "孙策获得甘宁的低点与自己的高点两张拼点牌");
    }
    {
        Pool pool;
        const int weapon = pool.take(CardType::QingGangJian);
        const int oldArmor = pool.take(CardType::BaGuaZhen);
        const int filler = pool.take(CardType::Tao);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangzhaozhanghong", Role::Lord, 3, {weapon, filler}), makeSeat("zhangfei", Role::Rebel, 4, {}, {oldArmor})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "直谏场景可加载");
        bool used = false, cardChosen = false, targetChosen = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) {
                if (!used) { const ActionOption* sk = findSkillOption(req, "zhijian"); if (!sk) return false; applyOption(*sk, resp); used = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "zhijian_card") { cardChosen = true; pickOption(resp, optionIndexByCard(req, weapon)); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "zhijian_target") { targetChosen = true; pickOption(resp, 0); return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && used && cardChosen && targetChosen, "直谏：将手牌中的装备牌置入其他角色装备区并摸一张牌");
        check(containsId(snapshotEquipIds(snap, 1), weapon) && !containsId(snapshotHandIds(snap, 0), weapon) && containsId(snapshotEquipIds(snap, 1), oldArmor), "张飞获得青釭剑，原八卦阵保留（不同栏位），手牌武器离开手牌");
        check(snap.players[0].handCount == 4, "张昭张纮摸1张牌后手牌数保持4（初始2+摸牌2-装备1+直谏摸1）");
    }
    {
        Pool pool;
        const std::vector<int> hand = pool.takeMany(CardType::Shan, 4);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 10);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zhangzhaozhanghong", Role::Lord, 3, {}), makeSeat("zhangfei", Role::Rebel, 4, hand)};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "固政场景可加载");
        bool played = false, discarded = false, picked = false;
        std::vector<int> discards;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { played = true; resp.type = ResponseType::EndPlay; return true; }
                return false;
            }
            if (req.kind == RequestKind::PlayAction) return false;
            if (req.kind == RequestKind::Discard && req.player == 1) {
                discarded = true; resp.type = ResponseType::Discard;
                for (int i = 0; i < req.minCards && i < static_cast<int>(req.cards.size()); ++i) {
                    resp.cardIds.push_back(req.cards[static_cast<std::size_t>(i)]);
                    discards.push_back(req.cards[static_cast<std::size_t>(i)]);
                }
                return true;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "guzheng_pick") {
                picked = true; pickOption(resp, 0); return true;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        check(dr.ok && dr.stopped && played && discarded && picked && discards.size() == 2, "固政：张飞弃牌阶段结束触发，张昭张纮交还其中一张并获得其余");
        check(containsId(snapshotHandIds(snap, 1), discards[0]) && !containsId(snapshotHandIds(snap, 1), discards[1]) && containsId(snapshotHandIds(snap, 0), discards[1]), "固政：第一张弃牌回到张飞手中，第二张由张昭张纮获得");
        check(snap.players[1].handCount == 5 && snap.players[0].handCount == 3, "张飞手牌6-2+1=5，张昭张纮摸牌阶段2张+固政获得1张=3");
    }
    {
        Pool pool;
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zuoci", Role::Lord, 3, {}), makeSeat("zhangfei", Role::Rebel, 4, {})};
        setup.deck = deck;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "化身场景可加载");
        const GameSnapshot before = engine.snapshot();
        const std::vector<CardPile>& initPiles = before.players[0].piles;
        int initCount = 0;
        for (const CardPile& cp : initPiles) if (cp.name == "化身") initCount = static_cast<int>(cp.labels.size());
        std::string oldSkill = before.players[0].activeHuashenSkill;
        std::string oldGen = before.players[0].activeHuashenGeneral;
        check(initCount == 2 && !oldSkill.empty() && !oldGen.empty() && !before.players[0].activeHuashenSkillName.empty(), "左慈开局随机获得2张暗置化身牌并声明其中一项技能");
        bool asked = false, pickedNew = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 0) return false;
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "huashen_start") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "huashen_pick") {
                const std::string oldName = engine.skillName(oldSkill);
                for (std::size_t i = 0; i < req.options.size(); ++i) {
                    const std::string& opt = req.options[i];
                    if (opt.find("·" + oldName) == std::string::npos) { pickedNew = true; pickOption(resp, static_cast<int>(i)); return true; }
                }
                return false;
            }
            return false;
        });
        const GameSnapshot after = engine.snapshot();
        const std::string newSkill = after.players[0].activeHuashenSkill;
        check(dr.ok && dr.stopped && asked && pickedNew && newSkill != oldSkill && !newSkill.empty(), "化身：回合开始时询问更换化身并声明新技能");
        check(engine.hasSkill(0, newSkill) && !engine.hasSkill(0, oldSkill), "化身技能动态增删：获得新声明技能并移除旧化身的临时技能");
    }
    {
        Pool pool;
        const int filler = pool.take(CardType::Shan);
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("zuoci", Role::Lord, 3, {filler}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "新生场景可加载");
        int labelsBefore = 0;
        const GameSnapshot beforeSnap = engine.snapshot();
        for (const CardPile& cp : beforeSnap.players[0].piles) if (cp.name == "化身") labelsBefore = static_cast<int>(cp.labels.size());
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::AskCard && req.purpose == "sha_shan") { resp.type = ResponseType::Pass; return true; }
            if (req.kind == RequestKind::ChooseOption && req.player == 0) { pickOption(resp, 0); return true; }
            if (req.kind == RequestKind::AskCard && req.player == 1) { resp.type = ResponseType::Pass; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        int labelsAfter = 0;
        for (const CardPile& cp : snap.players[0].piles) if (cp.name == "化身") labelsAfter = static_cast<int>(cp.labels.size());
        check(dr.ok && dr.stopped && played && snap.players[0].hp == 2, "新生：左慈受到1点伤害（3→2）");
        checkImpl(labelsAfter == labelsBefore + 1, "新生：每受1点伤害获得1张新化身牌（化身牌堆2→3）", "before=" + std::to_string(labelsBefore) + " after=" + std::to_string(labelsAfter) + " skills=" + std::to_string(snap.players[0].skillIds.size()));
    }
    {
        Pool pool;
        const int cost = pool.take(CardType::Tao);
        const int sha = pool.take(CardType::Sha);
        const int heartJudge = pool.take(CardType::Shan, Suit::Heart);
        const std::vector<int> deck = {pool.take(CardType::Shan), pool.take(CardType::Shan), heartJudge,
                                       pool.take(CardType::Shan), pool.take(CardType::Shan), pool.take(CardType::Shan)};
        ScenarioSetup setup;
        setup.seats = {makeSeat("caiwenji", Role::Lord, 3, {cost}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "悲歌场景可加载");
        bool played = false, asked = false, paid = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction) {
                if (req.player == 1 && !played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            if (req.kind == RequestKind::ChooseOption && req.player == 0 && req.purpose == "beige") { asked = true; pickOption(resp, optionIndexContaining(req, "发动")); return true; }
            if (req.kind == RequestKind::Discard && req.player == 0 && req.purpose == "beige_cost") { paid = true; resp.type = ResponseType::Discard; resp.cardIds = {cost}; return true; }
            if (req.kind == RequestKind::AskCard && req.player == 0 && req.purpose == "sha_shan") { resp.type = ResponseType::Pass; return true; }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && dr.stopped && played && asked && paid, "悲歌：蔡文姬受到杀伤害后弃置一张牌令其判定");
        check(snap.players[0].hp == 3 && !containsId(snapshotHandIds(snap, 0), cost), "悲歌判定为红桃：蔡文姬回复1点体力（2→3），代价牌已弃置");
        check(countEvent(events, RenderEventType::Judge) == 1 && hasTextContaining(events, "悲歌"), "悲歌判定1次并记录事件");
    }
    {
        Pool pool;
        const int sha = pool.take(CardType::Sha);
        const std::vector<int> deck = pool.takeMany(CardType::Shan, 8);
        ScenarioSetup setup;
        setup.seats = {makeSeat("caiwenji", Role::Lord, 1, {}), makeSeat("zhangfei", Role::Rebel, 4, {sha})};
        setup.deck = deck;
        setup.firstSeat = 1;
        Engine engine(GameConfig{});
        check(engine.beginScenario(setup), "断肠场景可加载");
        bool played = false;
        const DriveResult dr = drive(engine, [&](const ActionRequest& req, ActionResponse& resp) -> bool {
            if (req.kind == RequestKind::PlayAction && req.player == 1) {
                if (!played) { const ActionOption* opt = findPlayActionTargets(req, CardType::Sha, "", sha, {0}); if (!opt) return false; applyOption(*opt, resp); played = true; return true; }
                return false;
            }
            return false;
        });
        const GameSnapshot snap = engine.snapshot();
        const std::vector<RenderEvent> events = engine.drainEvents();
        check(dr.ok && played && !snap.players[0].alive && engine.finished(), "断肠：蔡文姬被张飞杀死，主公阵亡对局结束");
        check(!engine.hasSkill(1, "paoxiao") && engine.player(1).skills.empty(), "断肠：杀死蔡文姬的张飞失去所有武将技能（咆哮被移除）");
        check(countEvent(events, RenderEventType::Skill) > 0 && hasTextContaining(events, "失去所有"), "战报记录断肠与失去技能");
    }
}
