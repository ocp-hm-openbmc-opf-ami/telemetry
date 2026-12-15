#include "dbus_environment.hpp"
#include "errors.hpp"
#include "helpers.hpp"
#include "mocks/json_storage_mock.hpp"
#include "mocks/metric_mock.hpp"
#include "mocks/object_mapper_service.hpp"
#include "mocks/report_manager_mock.hpp"
#include "report.hpp"
#include "report_factory.hpp"
#include "sensor_cache.hpp"
#include "utils/conversion.hpp"

#include <boost/asio/spawn.hpp>

#include <exception>
#include <future>

using namespace testing;
using namespace std::string_literals;
using sdbusplus::message::object_path;

namespace
{
const std::string sensorPath1 = "/xyz/openbmc_project/sensors/power/P1";
const std::string sensorPath2 = "/xyz/openbmc_project/sensors/power/P2";

using SensorList = std::vector<std::tuple<object_path, std::string>>;

ReadingParameters::value_type readingItem(SensorList sensors, std::string op,
                                          std::string scope, uint64_t duration)
{
    return std::make_tuple(std::move(sensors), std::move(op), std::move(scope),
                           duration);
}

std::vector<ObjectMapperService::Entry> singleServiceTree()
{
    return {ObjectMapperService::Entry{sensorPath1, {"svc1"}},
            ObjectMapperService::Entry{sensorPath2, {"svc2"}}};
}
} // namespace

class TestReportFactory : public Test
{
  public:
    SensorCache sensorCache;
    ReportFactory sut{DbusEnvironment::getBus(),
                      DbusEnvironment::getObjServer(), sensorCache};
    NiceMock<ReportManagerMock> reportManagerMock;
    NiceMock<StorageMock> storageMock;

    LabeledMetricParameters param1{
        {LabeledSensorInfo{"svc1", sensorPath1, "m1"}},
        OperationType::avg,
        CollectionTimeScope::point,
        CollectionDuration(Milliseconds(0u))};
    LabeledMetricParameters param2{
        {LabeledSensorInfo{"svc2", sensorPath2, "m2"}},
        OperationType::max,
        CollectionTimeScope::interval,
        CollectionDuration(Milliseconds(1000u))};

    void TearDown() override
    {
        DbusEnvironment::synchronizeIoc();
    }

    template <class F>
    static std::string invalidArgumentProperty(F&& f)
    {
        try
        {
            f();
        }
        catch (const errors::InvalidArgument& e)
        {
            return std::string(e.propertyName.c_str());
        }
        return "<no exception>";
    }

    std::shared_ptr<NiceMock<MetricMock>> makeMetricMock(
        const LabeledMetricParameters& params)
    {
        auto metric = std::make_shared<NiceMock<MetricMock>>();
        ON_CALL(*metric, dumpConfiguration()).WillByDefault(Return(params));
        return metric;
    }
};

TEST_F(TestReportFactory, convertMetricParamsWithEmptyInputReturnsEmpty)
{
    EXPECT_THAT(sut.convertMetricParams(ReadingParameters{}), IsEmpty());
}

TEST_F(TestReportFactory, convertMetricParamsResolvesServiceAndKeepsValues)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath2), "m2"}},
                    utils::enumToString(OperationType::max),
                    utils::enumToString(CollectionTimeScope::interval), 1000)});

    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == param2);
}

TEST_F(TestReportFactory, convertMetricParamsUsesDefaultsForEmptyStrings)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath1), "m1"}}, "", "", 0)});

    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == param1);
}

TEST_F(TestReportFactory, convertMetricParamsDefaultsScopeWhenOnlyOperationSet)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath1), "m1"}},
                    utils::enumToString(OperationType::avg), "", 0)});

    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == param1);
}

TEST_F(TestReportFactory, convertMetricParamsSingleOperationForcesPointScope)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath1), "m1"}}, "SINGLE",
                    utils::enumToString(CollectionTimeScope::interval), 0)});

    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == param1);
}

TEST_F(TestReportFactory, convertMetricParamsConvertsMultipleItems)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto result = sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath1), "m1"}}, "", "", 0),
        readingItem({{object_path(sensorPath2), "m2"}},
                    utils::enumToString(OperationType::max),
                    utils::enumToString(CollectionTimeScope::interval), 1000)});

    ASSERT_THAT(result, SizeIs(2));
    EXPECT_TRUE(result[0] == param1);
    EXPECT_TRUE(result[1] == param2);
}

TEST_F(TestReportFactory, convertMetricParamsThrowsWhenSensorNotInTree)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto property = invalidArgumentProperty([this] {
        sut.convertMetricParams(ReadingParameters{readingItem(
            {{object_path("/xyz/openbmc_project/sensors/power/Unknown"), "m"}},
            "", "", 0)});
    });

    EXPECT_THAT(property, Eq("ReadingParameters"));
}

TEST_F(TestReportFactory, convertMetricParamsThrowsWhenSensorHasManyServices)
{
    ObjectMapperService mapper(std::vector<ObjectMapperService::Entry>{
        ObjectMapperService::Entry{sensorPath1, {"svc1", "svc1b"}}});
    ASSERT_TRUE(mapper.isStarted());

    auto property = invalidArgumentProperty([this] {
        sut.convertMetricParams(ReadingParameters{
            readingItem({{object_path(sensorPath1), "m1"}}, "", "", 0)});
    });

    EXPECT_THAT(property, Eq("ReadingParameters"));
}

TEST_F(TestReportFactory, convertMetricParamsPrefixesInvalidOperationType)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto property = invalidArgumentProperty([this] {
        sut.convertMetricParams(ReadingParameters{readingItem(
            {{object_path(sensorPath1), "m1"}}, "NotAnOperation", "", 0)});
    });

    EXPECT_THAT(property, Eq("ReadingParameters.OperationType"));
}

TEST_F(TestReportFactory, convertMetricParamsPrefixesInvalidTimeScope)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());

    auto property = invalidArgumentProperty([this] {
        sut.convertMetricParams(ReadingParameters{readingItem(
            {{object_path(sensorPath1), "m1"}},
            utils::enumToString(OperationType::avg), "NotAScope", 0)});
    });

    EXPECT_THAT(property, Eq("ReadingParameters.CollectionTimeScope"));
}

TEST_F(TestReportFactory, convertMetricParamsThrowsWhenMapperIsMissing)
{
    EXPECT_ANY_THROW(sut.convertMetricParams(ReadingParameters{
        readingItem({{object_path(sensorPath1), "m1"}}, "", "", 0)}));
}

TEST_F(TestReportFactory, convertMetricParamsWithYieldAndEmptyInputIsEmpty)
{
    std::promise<std::vector<LabeledMetricParameters>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(
                    sut.convertMetricParams(yield, ReadingParameters{}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    EXPECT_THAT(DbusEnvironment::waitForFuture(std::move(future)), IsEmpty());
}

TEST_F(TestReportFactory, convertMetricParamsWithYieldReturnsLabeledParams)
{
    ObjectMapperService mapper(singleServiceTree());
    ASSERT_TRUE(mapper.isStarted());
    std::promise<std::vector<LabeledMetricParameters>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(sut.convertMetricParams(
                    yield,
                    ReadingParameters{readingItem(
                        {{object_path(sensorPath2), "m2"}},
                        utils::enumToString(OperationType::max),
                        utils::enumToString(CollectionTimeScope::interval),
                        1000)}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    auto result = DbusEnvironment::waitForFuture(std::move(future));
    ASSERT_THAT(result, SizeIs(1));
    EXPECT_TRUE(result[0] == param2);
}

TEST_F(TestReportFactory, convertMetricParamsWithYieldThrowsWithoutMapper)
{
    std::promise<std::vector<LabeledMetricParameters>> promise;
    auto future = promise.get_future();

    boost::asio::spawn(
        DbusEnvironment::getIoc(),
        [&](boost::asio::yield_context yield) {
            try
            {
                promise.set_value(sut.convertMetricParams(
                    yield,
                    ReadingParameters{readingItem(
                        {{object_path(sensorPath1), "m1"}}, "", "", 0)}));
            }
            catch (...)
            {
                promise.set_exception(std::current_exception());
            }
        },
        boost::asio::detached);

    EXPECT_ANY_THROW(DbusEnvironment::waitForFuture(std::move(future)));
}

TEST_F(TestReportFactory, updateMetricsCreatesMetricsFromEmpty)
{
    std::vector<std::shared_ptr<interfaces::Metric>> metrics;

    sut.updateMetrics(metrics, false, {param1, param2});

    ASSERT_THAT(metrics, SizeIs(2));
    EXPECT_TRUE(metrics[0]->dumpConfiguration() == param1);
    EXPECT_TRUE(metrics[1]->dumpConfiguration() == param2);
}

TEST_F(TestReportFactory, updateMetricsReusesMatchingMetric)
{
    auto reused = makeMetricMock(param1);
    std::vector<std::shared_ptr<interfaces::Metric>> metrics = {reused};
    EXPECT_CALL(*reused, deinitialize()).Times(0);
    EXPECT_CALL(*reused, initialize()).Times(0);

    sut.updateMetrics(metrics, true, {param1});

    ASSERT_THAT(metrics, SizeIs(1));
    EXPECT_THAT(metrics[0], Eq(reused));
}

TEST_F(TestReportFactory, updateMetricsDeinitializesRemovedMetricWhenEnabled)
{
    auto kept = makeMetricMock(param1);
    auto removed = makeMetricMock(param2);
    std::vector<std::shared_ptr<interfaces::Metric>> metrics = {kept, removed};
    EXPECT_CALL(*removed, deinitialize());
    EXPECT_CALL(*kept, deinitialize()).Times(0);

    sut.updateMetrics(metrics, true, {param1});

    ASSERT_THAT(metrics, SizeIs(1));
    EXPECT_THAT(metrics[0], Eq(kept));
}

TEST_F(TestReportFactory, updateMetricsDoesNotDeinitializeWhenDisabled)
{
    auto removed = makeMetricMock(param2);
    std::vector<std::shared_ptr<interfaces::Metric>> metrics = {removed};
    EXPECT_CALL(*removed, deinitialize()).Times(0);

    sut.updateMetrics(metrics, false, {param1});

    ASSERT_THAT(metrics, SizeIs(1));
    EXPECT_TRUE(metrics[0]->dumpConfiguration() == param1);
}

TEST_F(TestReportFactory, updateMetricsInitializesNewMetricWhenEnabled)
{
    auto kept = makeMetricMock(param1);
    std::vector<std::shared_ptr<interfaces::Metric>> metrics = {kept};

    sut.updateMetrics(metrics, true, {param1, param2});

    ASSERT_THAT(metrics, SizeIs(2));
    EXPECT_THAT(metrics[0], Eq(kept));
    EXPECT_TRUE(metrics[1]->dumpConfiguration() == param2);
}

TEST_F(TestReportFactory, updateMetricsWithEmptyParamsClearsMetrics)
{
    auto removed = makeMetricMock(param1);
    std::vector<std::shared_ptr<interfaces::Metric>> metrics = {removed};
    EXPECT_CALL(*removed, deinitialize());

    sut.updateMetrics(metrics, true, {});

    EXPECT_THAT(metrics, IsEmpty());
}

TEST_F(TestReportFactory, makeCreatesReportWithGivenConfiguration)
{
    EXPECT_CALL(storageMock, store(_, _)).Times(AtLeast(1));

    auto report = sut.make(
        "FactoryReport", "Factory Report Name", ReportingType::onRequest,
        {ReportAction::logToMetricReportsCollection}, Milliseconds(0), 10,
        ReportUpdates::overwrite, reportManagerMock, storageMock,
        {param1, param2}, false, Readings{});

    ASSERT_THAT(report, NotNull());
    EXPECT_THAT(report->getId(), Eq("FactoryReport"));
    EXPECT_THAT(DbusEnvironment::getProperty<bool>(
                    report->getPath(), Report::reportIfaceName, "Enabled"),
                Eq(false));
    EXPECT_THAT(DbusEnvironment::getProperty<std::string>(
                    report->getPath(), Report::reportIfaceName,
                    "ReportingType"),
                Eq(utils::enumToString(ReportingType::onRequest)));
}

TEST_F(TestReportFactory, makeCreatesReportWithoutMetrics)
{
    auto report =
        sut.make("FactoryEmptyReport", "Empty", ReportingType::onRequest,
                 {ReportAction::logToMetricReportsCollection}, Milliseconds(0),
                 10, ReportUpdates::appendWrapsWhenFull, reportManagerMock,
                 storageMock, {}, true, Readings{});

    ASSERT_THAT(report, NotNull());
    EXPECT_THAT(DbusEnvironment::getProperty<bool>(
                    report->getPath(), Report::reportIfaceName, "Enabled"),
                Eq(true));
}
