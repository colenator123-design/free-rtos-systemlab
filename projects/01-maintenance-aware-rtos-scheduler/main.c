#include <FreeRTOS.h>
#include <event_groups.h>
#include <queue.h>
#include <semphr.h>
#include <task.h>
#include <timers.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SAMPLE_PERIOD_TICKS         pdMS_TO_TICKS(100)
#define REPORT_PERIOD_TICKS         pdMS_TO_TICKS(500)
#define MAINTENANCE_CYCLE_TICKS     pdMS_TO_TICKS(1200)
#define MAINTENANCE_DURATION_TICKS  pdMS_TO_TICKS(450)
#define SIMULATION_LENGTH_TICKS     pdMS_TO_TICKS(7000)

#define SENSOR_QUEUE_LENGTH         6U
#define TOTAL_RELEASES              30U
#define JOB_DEADLINE_TICKS          pdMS_TO_TICKS(260)

#define MAINTENANCE_ACTIVE_BIT      ( 1U << 0 )

typedef enum policy_id
{
    POLICY_NAIVE = 0,
    POLICY_AWARE = 1
} policy_id_t;

typedef struct job
{
    uint32_t sequence;
    TickType_t release_tick;
    BaseType_t critical;
} job_t;

typedef struct policy_metrics
{
    const char * name;
    uint32_t enqueued;
    uint32_t processed;
    uint32_t skipped;
    uint32_t dropped;
    uint32_t deadline_misses;
    uint32_t max_queue_depth;
    TickType_t total_latency;
    TickType_t max_latency;
} policy_metrics_t;

static StaticQueue_t xNaiveQueueStorage;
static StaticQueue_t xAwareQueueStorage;
static uint8_t ucNaiveQueueBuffer[ SENSOR_QUEUE_LENGTH * sizeof( job_t ) ];
static uint8_t ucAwareQueueBuffer[ SENSOR_QUEUE_LENGTH * sizeof( job_t ) ];
static QueueHandle_t xNaiveQueue = NULL;
static QueueHandle_t xAwareQueue = NULL;
static EventGroupHandle_t xSystemEvents = NULL;
static StaticEventGroup_t xSystemEventsStorage;
static SemaphoreHandle_t xMetricsMutex = NULL;
static StaticSemaphore_t xMetricsMutexStorage;
static TimerHandle_t xMaintenanceStartTimer = NULL;
static TimerHandle_t xMaintenanceEndTimer = NULL;
static StaticTimer_t xMaintenanceStartTimerStorage;
static StaticTimer_t xMaintenanceEndTimerStorage;
static volatile uint32_t ulReleasedJobs = 0;
static volatile BaseType_t xReleaseDone = pdFALSE;
static volatile BaseType_t xSimulationStop = pdFALSE;
static uint32_t ulMaintenanceWindows = 0;

static StaticTask_t xSensorTaskTCB;
static StaticTask_t xNaiveProcessingTaskTCB;
static StaticTask_t xAwareProcessingTaskTCB;
static StaticTask_t xReporterTaskTCB;
static StaticTask_t xSupervisorTaskTCB;
static StackType_t xSensorTaskStack[ configMINIMAL_STACK_SIZE * 4U ];
static StackType_t xNaiveProcessingTaskStack[ configMINIMAL_STACK_SIZE * 4U ];
static StackType_t xAwareProcessingTaskStack[ configMINIMAL_STACK_SIZE * 4U ];
static StackType_t xReporterTaskStack[ configMINIMAL_STACK_SIZE * 4U ];
static StackType_t xSupervisorTaskStack[ configMINIMAL_STACK_SIZE * 4U ];

static policy_metrics_t xMetrics[ 2 ] =
{
    { "naive", 0, 0, 0, 0, 0, 0, 0, 0 },
    { "aware", 0, 0, 0, 0, 0, 0, 0, 0 }
};

static void prvSensorTask( void * pvParameters );
static void prvProcessingTask( void * pvParameters );
static void prvReporterTask( void * pvParameters );
static void prvSupervisorTask( void * pvParameters );
static void prvMaintenanceStartCallback( TimerHandle_t xTimer );
static void prvMaintenanceEndCallback( TimerHandle_t xTimer );
static void prvWriteText( int iFd,
                          const char * pcText );
void vApplicationStackOverflowHook( TaskHandle_t xTask, char * pcTaskName );

static void prvWriteText( int iFd,
                          const char * pcText )
{
    size_t uxLength = strlen( pcText );

    while( uxLength > 0U )
    {
        ssize_t xWritten = write( iFd, pcText, uxLength );

        if( xWritten <= 0 )
        {
            break;
        }

        pcText += ( size_t ) xWritten;
        uxLength -= ( size_t ) xWritten;
    }
}

static QueueHandle_t prvQueueForPolicy( policy_id_t xPolicy )
{
    return ( xPolicy == POLICY_NAIVE ) ? xNaiveQueue : xAwareQueue;
}

static void prvLockMetrics( void )
{
    ( void ) xSemaphoreTake( xMetricsMutex, portMAX_DELAY );
}

static void prvUnlockMetrics( void )
{
    ( void ) xSemaphoreGive( xMetricsMutex );
}

static void prvUpdateMaxQueueDepth( policy_id_t xPolicy )
{
    uint32_t ulDepth = ( uint32_t ) uxQueueMessagesWaiting( prvQueueForPolicy( xPolicy ) );

    prvLockMetrics();
    if( ulDepth > xMetrics[ xPolicy ].max_queue_depth )
    {
        xMetrics[ xPolicy ].max_queue_depth = ulDepth;
    }
    prvUnlockMetrics();
}

static void prvRecordSkipped( policy_id_t xPolicy )
{
    prvLockMetrics();
    xMetrics[ xPolicy ].skipped++;
    prvUnlockMetrics();
}

static void prvRecordDropped( policy_id_t xPolicy )
{
    prvLockMetrics();
    xMetrics[ xPolicy ].dropped++;
    prvUnlockMetrics();
}

static void prvRecordEnqueued( policy_id_t xPolicy )
{
    prvLockMetrics();
    xMetrics[ xPolicy ].enqueued++;
    prvUnlockMetrics();
}

static void prvRecordProcessed( policy_id_t xPolicy,
                                TickType_t xLatency,
                                BaseType_t xDeadlineMiss )
{
    prvLockMetrics();
    xMetrics[ xPolicy ].processed++;
    xMetrics[ xPolicy ].total_latency += xLatency;
    if( xLatency > xMetrics[ xPolicy ].max_latency )
    {
        xMetrics[ xPolicy ].max_latency = xLatency;
    }
    if( xDeadlineMiss != pdFALSE )
    {
        xMetrics[ xPolicy ].deadline_misses++;
    }
    prvUnlockMetrics();
}

static BaseType_t prvShouldFinish( void )
{
    BaseType_t xDone;
    UBaseType_t uxNaiveWaiting;
    UBaseType_t uxAwareWaiting;

    taskENTER_CRITICAL();
    xDone = xReleaseDone;
    taskEXIT_CRITICAL();

    uxNaiveWaiting = uxQueueMessagesWaiting( xNaiveQueue );
    uxAwareWaiting = uxQueueMessagesWaiting( xAwareQueue );

    if( ( xDone != pdFALSE ) && ( uxNaiveWaiting == 0U ) && ( uxAwareWaiting == 0U ) )
    {
        return pdTRUE;
    }

    return pdFALSE;
}

static void prvMaintenanceStartCallback( TimerHandle_t xTimer )
{
    ( void ) xTimer;
    ulMaintenanceWindows++;
    ( void ) xEventGroupSetBits( xSystemEvents, MAINTENANCE_ACTIVE_BIT );
    ( void ) xTimerStart( xMaintenanceEndTimer, 0U );
}

static void prvMaintenanceEndCallback( TimerHandle_t xTimer )
{
    ( void ) xTimer;
    ( void ) xEventGroupClearBits( xSystemEvents, MAINTENANCE_ACTIVE_BIT );
}

static void prvSensorTask( void * pvParameters )
{
    TickType_t xLastWakeTime = xTaskGetTickCount();
    uint32_t ulSeq = 0;

    ( void ) pvParameters;

    for( ; ; )
    {
        job_t xJob;
        BaseType_t xMaintenanceActive;

        vTaskDelayUntil( &xLastWakeTime, SAMPLE_PERIOD_TICKS );

        if( ulSeq >= TOTAL_RELEASES )
        {
            taskENTER_CRITICAL();
            xReleaseDone = pdTRUE;
            taskEXIT_CRITICAL();
            vTaskDelete( NULL );
        }

        ulSeq++;
        ulReleasedJobs = ulSeq;

        xJob.sequence = ulSeq;
        xJob.release_tick = xTaskGetTickCount();
        xJob.critical = ( ( ulSeq % 5U ) == 0U ) ? pdTRUE : pdFALSE;

        xMaintenanceActive =
            ( ( xEventGroupGetBits( xSystemEvents ) & MAINTENANCE_ACTIVE_BIT ) != 0U ) ? pdTRUE : pdFALSE;

        if( xQueueSend( xNaiveQueue, &xJob, 0U ) == pdPASS )
        {
            prvRecordEnqueued( POLICY_NAIVE );
            prvUpdateMaxQueueDepth( POLICY_NAIVE );
        }
        else
        {
            prvRecordDropped( POLICY_NAIVE );
        }

        if( ( xMaintenanceActive != pdFALSE ) && ( xJob.critical == pdFALSE ) )
        {
            prvRecordSkipped( POLICY_AWARE );
        }
        else
        {
            if( xQueueSend( xAwareQueue, &xJob, 0U ) == pdPASS )
            {
                prvRecordEnqueued( POLICY_AWARE );
                prvUpdateMaxQueueDepth( POLICY_AWARE );
            }
            else
            {
                prvRecordDropped( POLICY_AWARE );
            }
        }
    }
}

static void prvProcessingTask( void * pvParameters )
{
    policy_id_t xPolicy = ( policy_id_t ) ( uintptr_t ) pvParameters;
    QueueHandle_t xQueue = prvQueueForPolicy( xPolicy );

    for( ; ; )
    {
        job_t xJob;
        TickType_t xProcessingTicks;
        TickType_t xLatency;
        BaseType_t xDeadlineMiss;
        BaseType_t xMaintenanceActive;

        if( xQueueReceive( xQueue, &xJob, pdMS_TO_TICKS( 100 ) ) != pdPASS )
        {
            if( ( xSimulationStop != pdFALSE ) && ( uxQueueMessagesWaiting( xQueue ) == 0U ) )
            {
                vTaskDelete( NULL );
            }
            continue;
        }

        xProcessingTicks = ( xJob.critical != pdFALSE ) ? pdMS_TO_TICKS( 180 ) : pdMS_TO_TICKS( 110 );
        xMaintenanceActive =
            ( ( xEventGroupGetBits( xSystemEvents ) & MAINTENANCE_ACTIVE_BIT ) != 0U ) ? pdTRUE : pdFALSE;

        if( xMaintenanceActive != pdFALSE )
        {
            xProcessingTicks += pdMS_TO_TICKS( 120 );
        }

        vTaskDelay( xProcessingTicks );

        xLatency = xTaskGetTickCount() - xJob.release_tick;
        xDeadlineMiss = ( xLatency > JOB_DEADLINE_TICKS ) ? pdTRUE : pdFALSE;
        prvRecordProcessed( xPolicy, xLatency, xDeadlineMiss );
    }
}

static void prvReporterTask( void * pvParameters )
{
    TickType_t xLastWakeTime = xTaskGetTickCount();

    ( void ) pvParameters;

    for( ; ; )
    {
        uint32_t ulNaiveProcessed;
        uint32_t ulAwareProcessed;
        uint32_t ulNaiveMisses;
        uint32_t ulAwareMisses;
        uint32_t ulNaiveDropped;
        uint32_t ulAwareDropped;
        uint32_t ulAwareSkipped;
        BaseType_t xMaintenanceActive;

        vTaskDelayUntil( &xLastWakeTime, REPORT_PERIOD_TICKS );

        prvLockMetrics();
        ulNaiveProcessed = xMetrics[ POLICY_NAIVE ].processed;
        ulAwareProcessed = xMetrics[ POLICY_AWARE ].processed;
        ulNaiveMisses = xMetrics[ POLICY_NAIVE ].deadline_misses;
        ulAwareMisses = xMetrics[ POLICY_AWARE ].deadline_misses;
        ulNaiveDropped = xMetrics[ POLICY_NAIVE ].dropped;
        ulAwareDropped = xMetrics[ POLICY_AWARE ].dropped;
        ulAwareSkipped = xMetrics[ POLICY_AWARE ].skipped;
        prvUnlockMetrics();

        xMaintenanceActive =
            ( ( xEventGroupGetBits( xSystemEvents ) & MAINTENANCE_ACTIVE_BIT ) != 0U ) ? pdTRUE : pdFALSE;

        {
            char cBuffer[ 256 ];
            int iLen = snprintf(
                cBuffer,
                sizeof( cBuffer ),
                "[tick=%llu] maintenance=%d released=%u q_naive=%u q_aware=%u processed=(%u/%u) misses=(%u/%u) dropped=(%u/%u) aware_skipped=%u\n",
                ( unsigned long long ) xTaskGetTickCount(),
                ( int ) xMaintenanceActive,
                ulReleasedJobs,
                ( unsigned ) uxQueueMessagesWaiting( xNaiveQueue ),
                ( unsigned ) uxQueueMessagesWaiting( xAwareQueue ),
                ulNaiveProcessed,
                ulAwareProcessed,
                ulNaiveMisses,
                ulAwareMisses,
                ulNaiveDropped,
                ulAwareDropped,
                ulAwareSkipped );

            if( iLen > 0 )
            {
                prvWriteText( STDOUT_FILENO, cBuffer );
            }
        }

        if( xSimulationStop != pdFALSE )
        {
            vTaskDelete( NULL );
        }
    }
}

static void prvPrintFinalSummary( void )
{
    uint32_t i;

    prvWriteText( STDOUT_FILENO, "\n=== Maintenance-Aware RTOS Scheduling Summary ===\n" );
    {
        char cHeader[ 128 ];
        int iHeaderLen = snprintf( cHeader,
                                   sizeof( cHeader ),
                                   "released_jobs=%u maintenance_windows=%u deadline_ticks=%llu\n",
                                   ulReleasedJobs,
                                   ulMaintenanceWindows,
                                   ( unsigned long long ) JOB_DEADLINE_TICKS );

        if( iHeaderLen > 0 )
        {
            prvWriteText( STDOUT_FILENO, cHeader );
        }
    }

    prvLockMetrics();
    for( i = 0; i < 2U; i++ )
    {
        double dAvgLatency = 0.0;

        if( xMetrics[ i ].processed != 0U )
        {
            dAvgLatency = ( double ) xMetrics[ i ].total_latency /
                          ( double ) xMetrics[ i ].processed;
        }

        {
            char cLine[ 256 ];
            int iLineLen = snprintf(
                cLine,
                sizeof( cLine ),
                "policy=%s enqueued=%u processed=%u skipped=%u dropped=%u misses=%u avg_latency_ticks=%.2f max_latency_ticks=%llu max_queue_depth=%u\n",
                xMetrics[ i ].name,
                xMetrics[ i ].enqueued,
                xMetrics[ i ].processed,
                xMetrics[ i ].skipped,
                xMetrics[ i ].dropped,
                xMetrics[ i ].deadline_misses,
                dAvgLatency,
                ( unsigned long long ) xMetrics[ i ].max_latency,
                xMetrics[ i ].max_queue_depth );

            if( iLineLen > 0 )
            {
                prvWriteText( STDOUT_FILENO, cLine );
            }
        }
    }
    prvUnlockMetrics();
}

static void prvSupervisorTask( void * pvParameters )
{
    TickType_t xStartTick = xTaskGetTickCount();

    ( void ) pvParameters;

    for( ; ; )
    {
        vTaskDelay( pdMS_TO_TICKS( 100 ) );

        if( ( xTaskGetTickCount() - xStartTick ) >= SIMULATION_LENGTH_TICKS )
        {
            break;
        }

        if( prvShouldFinish() != pdFALSE )
        {
            break;
        }
    }

    xSimulationStop = pdTRUE;
    prvPrintFinalSummary();
    vTaskEndScheduler();
    vTaskDelete( NULL );
}

int main( void )
{
    prvWriteText( STDOUT_FILENO, "Maintenance-Aware RTOS Scheduler Study\n" );

    xNaiveQueue = xQueueCreateStatic( SENSOR_QUEUE_LENGTH,
                                      sizeof( job_t ),
                                      ucNaiveQueueBuffer,
                                      &xNaiveQueueStorage );
    xAwareQueue = xQueueCreateStatic( SENSOR_QUEUE_LENGTH,
                                      sizeof( job_t ),
                                      ucAwareQueueBuffer,
                                      &xAwareQueueStorage );
    xSystemEvents = xEventGroupCreateStatic( &xSystemEventsStorage );
    xMetricsMutex = xSemaphoreCreateMutexStatic( &xMetricsMutexStorage );

    configASSERT( xNaiveQueue != NULL );
    configASSERT( xAwareQueue != NULL );
    configASSERT( xSystemEvents != NULL );
    configASSERT( xMetricsMutex != NULL );

    xMaintenanceStartTimer = xTimerCreateStatic(
        "maint_start",
        MAINTENANCE_CYCLE_TICKS,
        pdTRUE,
        NULL,
        prvMaintenanceStartCallback,
        &xMaintenanceStartTimerStorage );
    xMaintenanceEndTimer = xTimerCreateStatic(
        "maint_end",
        MAINTENANCE_DURATION_TICKS,
        pdFALSE,
        NULL,
        prvMaintenanceEndCallback,
        &xMaintenanceEndTimerStorage );

    configASSERT( xMaintenanceStartTimer != NULL );
    configASSERT( xMaintenanceEndTimer != NULL );

    configASSERT( xTaskCreateStatic( prvSensorTask,
                                     "sensor",
                                     configMINIMAL_STACK_SIZE * 4U,
                                     NULL,
                                     3,
                                     xSensorTaskStack,
                                     &xSensorTaskTCB ) != NULL );

    configASSERT( xTaskCreateStatic( prvProcessingTask,
                                     "naive_proc",
                                     configMINIMAL_STACK_SIZE * 4U,
                                     ( void * ) ( uintptr_t ) POLICY_NAIVE,
                                     2,
                                     xNaiveProcessingTaskStack,
                                     &xNaiveProcessingTaskTCB ) != NULL );

    configASSERT( xTaskCreateStatic( prvProcessingTask,
                                     "aware_proc",
                                     configMINIMAL_STACK_SIZE * 4U,
                                     ( void * ) ( uintptr_t ) POLICY_AWARE,
                                     2,
                                     xAwareProcessingTaskStack,
                                     &xAwareProcessingTaskTCB ) != NULL );

    configASSERT( xTaskCreateStatic( prvReporterTask,
                                     "report",
                                     configMINIMAL_STACK_SIZE * 4U,
                                     NULL,
                                     1,
                                     xReporterTaskStack,
                                     &xReporterTaskTCB ) != NULL );

    configASSERT( xTaskCreateStatic( prvSupervisorTask,
                                     "supervisor",
                                     configMINIMAL_STACK_SIZE * 4U,
                                     NULL,
                                     4,
                                     xSupervisorTaskStack,
                                     &xSupervisorTaskTCB ) != NULL );

    configASSERT( xTimerStart( xMaintenanceStartTimer, 0U ) == pdPASS );

    vTaskStartScheduler();

    return 0;
}

void vApplicationStackOverflowHook( TaskHandle_t xTask, char * pcTaskName )
{
    ( void ) xTask;
    {
        char cLine[ 128 ];
        int iLineLen = snprintf( cLine,
                                 sizeof( cLine ),
                                 "Stack overflow in task: %s\n",
                                 pcTaskName != NULL ? pcTaskName : "unknown" );

        if( iLineLen > 0 )
        {
            prvWriteText( STDERR_FILENO, cLine );
        }
    }
    abort();
}
