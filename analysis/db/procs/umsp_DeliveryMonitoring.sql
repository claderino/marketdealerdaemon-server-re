-- ===========================================================
-- Title		:	umsp_DeliveryMonitoring
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2012-12-04
-- Description	:	¹è¼Û ÁøÇà ÇöÈ²À» ¸ð´ÏÅÍ¸µ
-- ===========================================================
CREATE PROCEDURE dbo.umsp_DeliveryMonitoring
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		BEGIN
			SELECT	[1] + [2] + [3] + [4] + [5] + [7] + [8] + [9]	N'TotalCount',
					[1]	N'DeliveryReady',
					[2]	N'RetryReady',
					[3]	N'Reporting',
					[4]	N'ReportSuccess',
					[5]	N'PawnRemovalSuccess',
					[7]	N'ReportFailure',
					[8]	N'PawnRemovalFailure',
					[9]	N'PostRegistrationFailure'
			FROM	(
						SELECT	JobStatus
						FROM	dbo.Delivery
						WITH	(READUNCOMMITTED)
						WHERE	JobStatus IN (1, 2, 3, 4, 5, 7, 8, 9)
					)	Data
			PIVOT	(
						COUNT_BIG(JobStatus)
						FOR	JobStatus	IN ([1], [2], [3], [4], [5], [7], [8], [9])
					)	PivotData
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
