#include "dbus_environment.hpp"
#include "helpers.hpp"
#include "mocks/json_storage_mock.hpp"
#include "mocks/object_mapper_service.hpp"
#include "mocks/trigger_manager_mock.hpp"
#include "sensor_cache.hpp"
#include "trigger.hpp"
#include "trigger_factory.hpp"

#include <boost/asio/spawn.hpp>

#include <exception>
#include <future>
#include <stdexcept>

using namespace testing;
using namespace std::string_literals;
using sdbusplus::message::object_path;

namespace
{
const std::string sensorPath1 = "/xyz/openbmc_project/sensors/temperature/T1";
const std::string sensorPath2 = "/xyz/openbmc_project/sensors/temperature/T2";
const std::string sensorPath3 = "/xyz/openbmc_project/sensors/temperature/T3";
} // namespace

class TestTriggerFactory : public Test
{
  public:
    SensorCache sensorCache;
    TriggerFactory sut{DbusEnvironment::getBus(),
                       DbusEnvironment::getObjServer(), sensorCache};
    NiceMock<TriggerManagerMock> triggerManagerMock;
    NiceMock<StorageMock> storageMock;
    std::shared_ptr<std::vector<std::string>> reportIds =
        std::make_shared<std::vector<std::string>>(
            std::vector<std::string>{"Report1"});
    std::vector<TriggerAction> actions = {TriggerAction::UpdateReport};
    Sensors noSensors;
    std::vector<std::shared_ptr<interfaces::Threshold>> thresholds;

    numeric::LabeledThresholdParam numeric1{
        numeric::Type::lowerCritical, 10, numeric::Direction::decreasing, 0.5};
    numeric::LabeledThresholdParam numeric2{
        numeric::Type::upperCritical, 10, numeric::Direction::increasing, 90.2};
    numeric::LabeledThresholdParam numeric3{numeric::Type::upperWarning, 0,
                                            numeric::Direction::either, 70.0};

    discrete::LabeledThresholdParam discrete1{
        "userId", discrete::Severity::warning, 10, "15.2"};
    discrete::LabeledThresholdParam discrete2{
        "userId_2", discrete::Severity::critical, 5, "32.7"};

    void TearDown() override
    {
        DbusEnvironment::synchronizeIoc();
    }

    void update(const LabeledTriggerThresholdParams& params)
    {
        sut.updateThresholds(thresholds, "TriggerId", actions, reportIds,
                             noSensors, params);
    }

    static LabeledSensorInfo info(const std::string& service,
                                  const std::string& path,
                                  const std::string& metadata)
    {
        return LabeledSensorInfo(service, path, metadata);
    }
};

TEST_F(TestTriggerFactory, updateThresholdsNumericCreatesThresholdsFromEmpty)
{
    update(std::vector<numeric::LabeledThresholdParam>{numeric1, numeric2});

    ASSERT_THAT(thresholds, SizeIs(2));
    EXPECT_THAT(std::get<numeric::LabeledThresholdParam>(
                    thresholds[0]->getThresholdParam()),
                Eq(numeric1));
    EXPECT_THAT(std::get<numeric::LabeledThresholdParam>(
                    thresholds[1]->getThresholdParam()),
                Eq(numeric2));
}

TEST_F(TestTriggerFactory, updateThresholdsNumericReusesMatchingThresholds)
{
    update(std::vector<numeric::LabeledThresholdParam>{numeric1, numeric2});
    ASSERT_THAT(thresholds, SizeIs(2));
    auto reused = thresholds[1];

    update(std::vector<numeric::LabeledThresholdParam>{numeric2, numeric3});

    ASSERT_THAT(thresholds, SizeIs(2));
    EXPECT_THAT(thresholds[0], Eq(reused));
    EXPECT_THAT(std::get<numeric::LabeledThresholdParam>(
                    thresholds[1]->getThresholdParam()),
                Eq(numeric3));
}

TEST_F(TestTriggerFactory, updateThresholdsNumericWithEmptyParamsClears)
{
    update(std::vector<numeric::LabeledThresholdParam>{numeric1});
    ASSERT_THAT(thresholds, SizeIs(1));

    update(std::vector<numeric::LabeledThresholdParam>{});

    EXPECT_THAT(thresholds, IsEmpty());
}

TEST_F(TestTriggerFactory, updateThresholdsNumericCreatesLogActions)
{
    actions = {TriggerAction::LogToRedfishEventLog,
               TriggerAction::UpdateReport};

    update(std::vector<numeric::LabeledThresholdParam>{numeric1, numeric3});

    EXPECT_THAT(thresholds, SizeIs(2));
}

TEST_F(TestTriggerFactory, updateThresholdsDiscreteCreatesThresholdsFromEmpty)
{
    update(std::vector<discrete::LabeledThresholdParam>{discrete1, discrete2});

    ASSERT_THAT(thresholds, SizeIs(2));
    EXPECT_THAT(std::get<discrete::LabeledThresholdParam>(
                    thresholds[0]->getThresholdParam()),
                Eq(discrete1));
    EXPECT_THAT(std::get<discrete::LabeledThresholdParam>(
                    thresholds[1]->getThresholdParam()),
                Eq(discrete2));
}

TEST_F(TestTriggerFactory, updateThresholdsDiscreteReusesMatchingThresholds)
{
    update(std::vector<discrete::LabeledThresholdParam>{discrete1, discrete2});
    ASSERT_THAT(thresholds, SizeIs(2));
    auto reused = thresholds[1];

    update(std::vector<discrete::LabeledThresholdParam>{discrete2});

    ASSERT_THAT(thresholds, SizeIs(1));
    EXPECT_THAT(thresholds[0], Eq(reused));
}

TEST_F(TestTriggerFactory, updateThresholdsDiscreteCreatesLogActions)
{
    actions = {TriggerAction::LogToRedfishEventLog,
               TriggerAction::UpdateReport};

    update(std::vector<discrete::LabeledThresholdParam>{discrete1});

    EXPECT_THAT(thresholds, SizeIs(1));
}

TEST_F(TestTriggerFactory, updateThresholdsDiscreteEmptyParamsMakesOnChange)
{
    update(std::vector<discrete::LabeledThresholdParam>{});

    ASSERT_THAT(thresholds, SizeIs(1));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(
        thresholds[0]->getThresholdParam()));
}

TEST_F(TestTriggerFactory, updateThresholdsOnChangeWithLogActionIsCreated)
{
    actions = {TriggerAction::LogToRedfishEventLog,
               TriggerAction::UpdateReport};

    update(std::vector<discrete::LabeledThresholdParam>{});

    ASSERT_THAT(thresholds, SizeIs(1));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(
        thresholds[0]->getThresholdParam()));
}

TEST_F(TestTriggerFactory, updateThresholdsOnChangeIsKeptWhenParamsStayEmpty)
{
    update(std::vector<discrete::LabeledThresholdParam>{});
    ASSERT_THAT(thresholds, SizeIs(1));
    auto onChange = thresholds[0];

    update(std::vector<discrete::LabeledThresholdParam>{});

    ASSERT_THAT(thresholds, SizeIs(1));
    EXPECT_THAT(thresholds[0], Eq(onChange));
}

TEST_F(TestTriggerFactory, updateThresholdsOnChangeIsReplacedByDiscrete)
{
    update(std::vector<discrete::LabeledThresholdParam>{});
    ASSERT_THAT(thresholds, SizeIs(1));

    update(std::vector<discrete::LabeledThresholdParam>{discrete1, discrete2});

    ASSERT_THAT(thresholds, SizeIs(2));
    EXPECT_TRUE(std::holds_alternative<discrete::LabeledThresholdParam>(
        thresholds[0]->getThresholdParam()));
    EXPECT_TRUE(std::holds_alternative<discrete::LabeledThresholdParam>(
        thresholds[1]->getThresholdParam()));
}

TEST_F(TestTriggerFactory, updateThresholdsDiscreteIsReplacedByOnChange)
{
    update(std::vector<discrete::LabeledThresholdParam>{discrete1});
    ASSERT_THAT(thresholds, SizeIs(1));

    update(std::vector<discrete::LabeledThresholdParam>{});

    ASSERT_THAT(thresholds, SizeIs(1));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(
        thresholds[0]->getThresholdParam()));
}

TEST_F(TestTriggerFactory, updateSensorsCreatesSensorsFromEmpty)
{
    Sensors sensors;
    std::vector<LabeledSensorInfo> infos = {info("svc1", sensorPath1, "m1"),
                                            info("svc2", sensorPath2, "")};

    sut.updateSensors(sensors, infos);

    ASSERT_THAT(sensors, SizeIs(2));
    EXPECT_TRUE(sensors[0]->getLabeledSensorInfo() == infos[0]);
    EXPECT_TRUE(sensors[1]->getLabeledSensorInfo() == infos[1]);
}

TEST_F(TestTriggerFactory, updateSensorsReusesExistingSensors)
{
    Sensors sensors;
    sut.updateSensors(sensors, {info("svc1", sensorPath1, "m1"),
                                info("svc2", sensorPath2, "m2")});
    ASSERT_THAT(sensors, SizeIs(2));
    auto reused = sensors[1];

    sut.updateSensors(sensors, {info("svc2", sensorPath2, "m2"),
                                info("svc3", sensorPath3, "m3")});

    ASSERT_THAT(sensors, SizeIs(2));
    EXPECT_THAT(sensors[0], Eq(reused));
    EXPECT_TRUE(sensors[1]->getLabeledSensorInfo() ==
                info("svc3", sensorPath3, "m3"));
}

TEST_F(TestTriggerFactory, updateSensorsWithEmptyListClearsSensors)
{
    Sensors sensors;
    sut.updateSensors(sensors, {info("svc1", sensorPath1, "m1")});
    ASSERT_THAT(sensors, SizeIs(1));

    sut.updateSensors(sensors, {});

    EXPECT_THAT(sensors, IsEmpty());
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoWithEmptyInfoReturnsEmpty)
{
    EXPECT_THAT(sut.getLabeledSensorsInfo(SensorsInfo{}), IsEmpty());
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoReturnsServiceFromMapper)
{
    ObjectMapperService mapper(std::vector<ObjectMapperService::Entry>{
        ObjectMapperService::Entry{sensorPath1, {"svc1"}},
        ObjectMapperService::Entry{sensorPath2, {"svc2"}}});
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.getLabeledSensorsInfo(SensorsInfo{
        {object_path(sensorPath2), "m2"}, {object_path(sensorPath1), "m1"}});

    ASSERT_THAT(result, SizeIs(2));
    EXPECT_TRUE(result[0] == info("svc2", sensorPath2, "m2"));
    EXPECT_TRUE(result[1] == info("svc1", sensorPath1, "m1"));
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoThrowsWhenSensorNotInTree)
{
    ObjectMapperService mapper(std::vector<ObjectMapperService::Entry>{
        ObjectMapperService::Entry{sensorPath1, {"svc1"}}});
    ASSERT_TRUE(mapper.isStarted());

    EXPECT_THROW(sut.getLabeledSensorsInfo(
                     SensorsInfo{{object_path(sensorPath3), "m3"}}),
                 std::runtime_error);
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoThrowsWhenMapperIsMissing)
{
    EXPECT_ANY_THROW(sut.getLabeledSensorsInfo(
        SensorsInfo{{object_path(sensorPath1), "m1"}}));
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoWithYieldAndEmptyInfoIsEmpty)
{
    std::promise<std::vector<LabeledSensorInfo>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(sut.getLabeledSensorsInfo(yield, {}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    EXPECT_THAT(DbusEnvironment::waitForFuture(std::move(future)), IsEmpty());
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoWithYieldReturnsService)
{
    ObjectMapperService mapper(std::vector<ObjectMapperService::Entry>{
        ObjectMapperService::Entry{sensorPath1, {"svc1"}}});
    ASSERT_TRUE(mapper.isStarted());
    std::promise<std::vector<LabeledSensorInfo>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(sut.getLabeledSensorsInfo(
                    yield, SensorsInfo{{object_path(sensorPath1), "m1"}}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    auto result = DbusEnvironment::waitForFuture(std::move(future));
    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == info("svc1", sensorPath1, "m1"));
}

TEST_F(TestTriggerFactory, getLabeledSensorsInfoWithYieldThrowsWithoutMapper)
{
    std::promise<std::vector<LabeledSensorInfo>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(sut.getLabeledSensorsInfo(
                    yield, SensorsInfo{{object_path(sensorPath1), "m1"}}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    EXPECT_ANY_THROW(DbusEnvironment::waitForFuture(std::move(future)));
}

TEST_F(TestTriggerFactory, makeCreatesNumericTrigger)
{
    EXPECT_CALL(storageMock, store(_, _));

    auto trigger =
        sut.make("FactoryNumeric", "Numeric Name",
                 {actionToString(TriggerAction::UpdateReport)}, {"Report1"},
                 triggerManagerMock, storageMock,
                 std::vector<numeric::LabeledThresholdParam>{numeric1},
                 {info("svc1", sensorPath1, "m1")});

    ASSERT_THAT(trigger, NotNull());
    EXPECT_THAT(trigger->getId(), Eq("FactoryNumeric"));
    EXPECT_THAT(DbusEnvironment::getProperty<std::string>(
                    trigger->getPath(), Trigger::triggerIfaceName, "Name"),
                Eq("Numeric Name"));
    EXPECT_THAT(DbusEnvironment::getProperty<bool>(
                    trigger->getPath(), Trigger::triggerIfaceName, "Discrete"),
                Eq(false));
}

TEST_F(TestTriggerFactory, makeCreatesDiscreteTrigger)
{
    auto trigger = sut.make(
        "FactoryDiscrete", "Discrete Name",
        {actionToString(TriggerAction::LogToRedfishEventLog),
         actionToString(TriggerAction::UpdateReport)},
        {"Report1"}, triggerManagerMock, storageMock,
        std::vector<discrete::LabeledThresholdParam>{discrete1, discrete2}, {});

    ASSERT_THAT(trigger, NotNull());
    EXPECT_THAT(DbusEnvironment::getProperty<bool>(
                    trigger->getPath(), Trigger::triggerIfaceName, "Discrete"),
                Eq(true));
    EXPECT_THAT(
        DbusEnvironment::getProperty<std::vector<std::string>>(
            trigger->getPath(), Trigger::triggerIfaceName, "TriggerActions"),
        UnorderedElementsAre(
            actionToString(TriggerAction::LogToRedfishEventLog),
            actionToString(TriggerAction::UpdateReport)));
}

TEST_F(TestTriggerFactory, makeThrowsOnUnknownTriggerAction)
{
    EXPECT_ANY_THROW(
        sut.make("FactoryBadAction", "Name", {"UnknownAction"}, {"Report1"},
                 triggerManagerMock, storageMock,
                 std::vector<numeric::LabeledThresholdParam>{numeric1}, {}));
}
