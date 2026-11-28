-- ===========================================================
-- Title		:	usp_UpdateAccountGrossIncome
-- Author		:	Á¤½Ã¿µ / Seeyoung Jeong (sonador@ncsoft.com)
-- Create date	:	2013-06-13
-- Description	:	ÃÑ ¼öÀÔ °»½Å
-- ===========================================================
CREATE PROCEDURE dbo.usp_UpdateAccountGrossIncome
(
	@AccountID			UNIQUEIDENTIFIER,
	@SaleIncome			BIGINT,
	@RuleResetTime		INT,
	@GrossIncome		BIGINT	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@GrossIncome	= 0;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
			
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		IF	(	@AccountID IS NULL
				OR	(ISNULL(@SaleIncome, -1) <= 0)
				OR	ISNULL(@RuleResetTime, -1) NOT BETWEEN 0 AND 23	)	BEGIN
			DECLARE	@accountIdStr	NCHAR(36) = CAST(@AccountID AS  NCHAR(32));
			RAISERROR(N'invalid parameter, accountId:%s, saleIncome:%I64d, ruleResetTime:%d', 16, @ERR_FAILURE, @accountIdStr, @SaleIncome, @RuleResetTime);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@currentTime	DATETIME	= GETDATE();
			SET		@GrossIncome	= @SaleIncome;
			
			MERGE	dbo.AccountRecord
					WITH (FORCESEEK)
					AS	T
			USING	(
						SELECT	@AccountID
					)	S
					(	AccountID	)
			ON		T.AccountID = S.AccountID
			WHEN	MATCHED THEN
					UPDATE
					SET		@GrossIncome				=	CASE
																WHEN	DATEADD(HOUR, -@RuleResetTime, @currentTime) < CAST(DATEADD(HOUR, -@RuleResetTime+24, GrossIncomeLastUpdateTime) AS DATE)	THEN	GrossIncome + @SaleIncome
																ELSE	@SaleIncome
															END,
							GrossIncome					=	CASE
																WHEN	DATEADD(HOUR, -@RuleResetTime, @currentTime) < CAST(DATEADD(HOUR, -@RuleResetTime+24, GrossIncomeLastUpdateTime) AS DATE)	THEN	GrossIncome + @SaleIncome
																ELSE	@SaleIncome
															END,
							GrossIncomeLastUpdateTime	=	@currentTime
			WHEN	NOT MATCHED BY TARGET THEN
					INSERT	(
						AccountID,
						AccumulatedSaleCount,
						AccumulatedSaleCountLastUpdateTime,
						GrossIncome,
						GrossIncomeLastUpdateTime
					)
					VALUES	(
						S.AccountID,
						0,
						NULL,
						@SaleIncome,
						@currentTime
					)
			OPTION	(LOOP JOIN);
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to update account gross income, accountId:%s, saleIncome:%I64d, ruleResetTime:%d', 16, @ERR_FAILURE, @accountIdStr, @SaleIncome, @RuleResetTime);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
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
